#include "midi_alsa.h"

#include <alsa/asoundlib.h>
#include <poll.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "config.h"

namespace og::zero {

AlsaSeqMidi::~AlsaSeqMidi() {
  if (seq_) snd_seq_close(seq_);
}

bool AlsaSeqMidi::open(og::platform::MidiInput& in, std::string& why) {
  if (snd_seq_open(&seq_, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK) < 0) {
    seq_ = nullptr;
    why = "no ALSA sequencer (/dev/snd/seq)";
    return false;
  }
  snd_seq_set_client_name(seq_, og::config::kProductName);
  self_ = snd_seq_client_id(seq_);
  port_ = snd_seq_create_simple_port(seq_, "MIDI in", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                     SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
  if (port_ < 0) {
    why = "the sequencer refused a port";
    snd_seq_close(seq_);
    seq_ = nullptr;
    return false;
  }
  // v0.98.6.1: what we send comes from this port (to each destination directly).
  outPort_ = snd_seq_create_simple_port(seq_, "MIDI out", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
                                        SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
  // Ports that come and go (the system's announce port).
  snd_seq_connect_from(seq_, port_, SND_SEQ_CLIENT_SYSTEM, SND_SEQ_PORT_SYSTEM_ANNOUNCE);
  pollfd pfd{};
  if (snd_seq_poll_descriptors(seq_, &pfd, 1, POLLIN) == 1) fd_ = pfd.fd;
  // The ports there now.
  snd_seq_client_info_t* ci;
  snd_seq_port_info_t* pi;
  snd_seq_client_info_alloca(&ci);
  snd_seq_port_info_alloca(&pi);
  snd_seq_client_info_set_client(ci, -1);
  while (snd_seq_query_next_client(seq_, ci) >= 0) {
    const int client = snd_seq_client_info_get_client(ci);
    snd_seq_port_info_set_client(pi, client);
    snd_seq_port_info_set_port(pi, -1);
    while (snd_seq_query_next_port(seq_, pi) >= 0) consider(in, client, snd_seq_port_info_get_port(pi));
  }
  return true;
}

int AlsaSeqMidi::sourceOf(int client, int port) const {
  for (const Port& p : ports_)
    if (!p.out && p.client == client && p.port == port) return p.source;
  return -1;
}

void AlsaSeqMidi::consider(og::platform::MidiInput& in, int client, int port) {
  if (client == self_ || client == SND_SEQ_CLIENT_SYSTEM) return;
  for (const Port& p : ports_)
    if (p.client == client && p.port == port) return;  // known already (either way)
  snd_seq_client_info_t* ci;
  snd_seq_port_info_t* pi;
  snd_seq_client_info_alloca(&ci);
  snd_seq_port_info_alloca(&pi);
  if (snd_seq_get_any_client_info(seq_, client, ci) < 0 || snd_seq_get_any_port_info(seq_, client, port, pi) < 0) return;
  const unsigned caps = snd_seq_port_info_get_capability(pi);
  const unsigned type = snd_seq_port_info_get_type(pi);
  if (caps & SND_SEQ_PORT_CAP_NO_EXPORT) return;
  if (!(type & SND_SEQ_PORT_TYPE_MIDI_GENERIC)) return;  // a MIDI instrument (not PipeWire's own ports)
  std::string device = snd_seq_client_info_get_name(ci);
  if (device == "Midi Through" && !through_) return;  // the kernel's loopback, never an instrument
  std::string name = snd_seq_port_info_get_name(pi);
  while (!name.empty() && name.back() == ' ') name.pop_back();  // the kernel pads port names
  if (name.rfind(device, 0) != 0) name = device + " " + name;  // "PCR MIDI 1"; else "<device> <port>"
  if (device == "f_midi") device = name = "USB (PC)";  // v0.98.6.2: our own USB MIDI device (the gadget)
  const unsigned readable = SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ;
  const unsigned writable = SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE;
  if ((caps & readable) == readable && snd_seq_connect_from(seq_, port_, client, port) >= 0) {
    const int source = in.addSource(device, name);
    if (source >= 0)
      ports_.push_back(Port{client, port, source});
    else
      snd_seq_disconnect_from(seq_, port_, client, port);
  }
  // v0.98.6.1: a destination. v0.98.6.2.1: our output port is connected to it
  // first: a kernel MIDI port (a USB keyboard's MIDI OUT, the USB gadget
  // f_midi) opens its output only while someone is subscribed to it, and drops
  // what is sent directly before that (Midi Through, used by the v0.98.6.1
  // test, has nothing to open, which hid it). Connected before addDestination,
  // which may send the GM program at once.
  if ((caps & writable) == writable && outPort_ >= 0 && snd_seq_connect_to(seq_, outPort_, client, port) >= 0) {
    const int dest = in.addDestination(device, name, this, client << 8 | port);
    if (dest >= 0)
      ports_.push_back(Port{client, port, dest, true});
    else
      snd_seq_disconnect_to(seq_, outPort_, client, port);
  }
}

void AlsaSeqMidi::drop(og::platform::MidiInput& in, int client, int port) {
  for (size_t k = 0; k < ports_.size();) {
    const Port p = ports_[k];
    if (p.client == client && (port < 0 || p.port == port)) {
      ports_.erase(ports_.begin() + static_cast<std::ptrdiff_t>(k));
      if (p.out)
        in.removeDestination(p.source);
      else
        in.removeSource(p.source);
    } else {
      ++k;
    }
  }
}

void AlsaSeqMidi::read(og::platform::MidiInput& in, double nowMs) {
  if (!seq_) return;
  snd_seq_event_t* ev = nullptr;
  for (;;) {
    const int r = snd_seq_event_input(seq_, &ev);
    if (r == -ENOSPC) continue;  // the input overran (some events lost): go on
    if (r < 0 || !ev) break;     // -EAGAIN: nothing more
    const int src = sourceOf(ev->source.client, ev->source.port);
    const uint8_t ch = ev->data.note.channel & 0x0F;
    switch (ev->type) {
      case SND_SEQ_EVENT_PORT_START: consider(in, ev->data.addr.client, ev->data.addr.port); break;
      case SND_SEQ_EVENT_PORT_EXIT: drop(in, ev->data.addr.client, ev->data.addr.port); break;
      case SND_SEQ_EVENT_CLIENT_EXIT: drop(in, ev->data.addr.client, -1); break;
      case SND_SEQ_EVENT_NOTEON:
        in.message(src, static_cast<uint8_t>(0x90 | ch), ev->data.note.note & 0x7F, ev->data.note.velocity & 0x7F, nowMs);
        break;
      case SND_SEQ_EVENT_NOTEOFF:
        in.message(src, static_cast<uint8_t>(0x80 | ch), ev->data.note.note & 0x7F, ev->data.note.velocity & 0x7F, nowMs);
        break;
      case SND_SEQ_EVENT_KEYPRESS:
        in.message(src, static_cast<uint8_t>(0xA0 | ch), ev->data.note.note & 0x7F, ev->data.note.velocity & 0x7F, nowMs);
        break;
      case SND_SEQ_EVENT_CONTROLLER:
        in.message(src, static_cast<uint8_t>(0xB0 | (ev->data.control.channel & 0x0F)), ev->data.control.param & 0x7F,
                   ev->data.control.value & 0x7F, nowMs);
        break;
      case SND_SEQ_EVENT_PGMCHANGE:
        in.message(src, static_cast<uint8_t>(0xC0 | (ev->data.control.channel & 0x0F)), ev->data.control.value & 0x7F, 0, nowMs);
        break;
      case SND_SEQ_EVENT_CHANPRESS:
        in.message(src, static_cast<uint8_t>(0xD0 | (ev->data.control.channel & 0x0F)), ev->data.control.value & 0x7F, 0, nowMs);
        break;
      case SND_SEQ_EVENT_PITCHBEND: {
        const int v = std::clamp(ev->data.control.value + 8192, 0, 16383);
        in.message(src, static_cast<uint8_t>(0xE0 | (ev->data.control.channel & 0x0F)), v & 0x7F, (v >> 7) & 0x7F, nowMs);
        break;
      }
      case SND_SEQ_EVENT_CLOCK: in.message(src, 0xF8, 0, 0, nowMs); break;
      case SND_SEQ_EVENT_START: in.message(src, 0xFA, 0, 0, nowMs); break;
      case SND_SEQ_EVENT_CONTINUE: in.message(src, 0xFB, 0, 0, nowMs); break;
      case SND_SEQ_EVENT_STOP: in.message(src, 0xFC, 0, 0, nowMs); break;
      default: break;  // SysEx, active sensing, (un)subscriptions, ...
    }
  }
}

void AlsaSeqMidi::send(int handle, const uint8_t* b, int n) {
  if (!seq_ || outPort_ < 0 || n < 1) return;
  snd_seq_event_t ev;
  snd_seq_ev_clear(&ev);
  snd_seq_ev_set_source(&ev, outPort_);
  snd_seq_ev_set_dest(&ev, handle >> 8, handle & 0xFF);
  snd_seq_ev_set_direct(&ev);
  const uint8_t ch = b[0] & 0x0F;
  switch (b[0] & 0xF0) {
    case 0x90: if (n < 3) return; snd_seq_ev_set_noteon(&ev, ch, b[1], b[2]); break;
    case 0x80: if (n < 3) return; snd_seq_ev_set_noteoff(&ev, ch, b[1], b[2]); break;
    case 0xB0: if (n < 3) return; snd_seq_ev_set_controller(&ev, ch, b[1], b[2]); break;
    case 0xC0: if (n < 2) return; snd_seq_ev_set_pgmchange(&ev, ch, b[1]); break;
    case 0xF0:
      if (b[0] == 0xF8) ev.type = SND_SEQ_EVENT_CLOCK;
      else if (b[0] == 0xFA) ev.type = SND_SEQ_EVENT_START;
      else if (b[0] == 0xFB) ev.type = SND_SEQ_EVENT_CONTINUE;
      else if (b[0] == 0xFC) ev.type = SND_SEQ_EVENT_STOP;
      else return;
      break;
    default: return;
  }
  snd_seq_event_output_direct(seq_, &ev);  // -EAGAIN (the kernel's pool full): lost
}

void AlsaSeqMidi::close(og::platform::MidiInput& in) {
  while (!ports_.empty()) drop(in, ports_.front().client, -1);
  if (seq_) snd_seq_close(seq_);
  seq_ = nullptr;
  fd_ = -1;
  outPort_ = -1;
}

}  // namespace og::zero
