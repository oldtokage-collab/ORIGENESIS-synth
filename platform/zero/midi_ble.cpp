#include "midi_ble.h"

#include <dbus/dbus.h>
#include <dirent.h>
#include <sys/epoll.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>

#include "config.h"

namespace og::zero {

namespace {

constexpr const char* kMidiService = "03b80e5a-ede8-4b33-a751-6ce34ec4c700";
constexpr const char* kMidiIo = "7772e5db-3868-4112-a1a9-f2669d106bf3";
constexpr const char* kAdapter = "/org/bluez/hci0";
constexpr const char* kRoot = "/og/ble";
constexpr const char* kSvc = "/og/ble/service0";
constexpr const char* kChr = "/og/ble/service0/char0";
constexpr const char* kAdv = "/og/ble/adv0";
constexpr const char* kAgent = "/og/ble/agent";
constexpr const char* kProps = "org.freedesktop.DBus.Properties";
constexpr const char* kObjMgr = "org.freedesktop.DBus.ObjectManager";
constexpr const char* kChrIf = "org.bluez.GattCharacteristic1";
constexpr const char* kSvcIf = "org.bluez.GattService1";
constexpr const char* kAdvIf = "org.bluez.LEAdvertisement1";
constexpr const char* kAgentIf = "org.bluez.Agent1";
constexpr const char* kDevIf = "org.bluez.Device1";
constexpr double kRetryMs = 5000.0;
constexpr uint16_t kSvcHandle = 0x0200;  // v0.98.6.3.1: service 0x0200, I/O 0x0201-0x0202, its CCC 0x0203
constexpr double kAdvFastMs = 30000.0;    // the short advertising interval this long

enum What : int { kObjects, kRegApp, kRegAgent, kDefaultAgent, kRegAdv, kUnregAdv, kRemove };

double monoMs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

// --- writing a{sv} entries ---
void entry(DBusMessageIter* dict, const char* key, int type, const char* sig, const void* value) {
  DBusMessageIter e, v;
  dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &e);
  dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
  dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, sig, &v);
  dbus_message_iter_append_basic(&v, type, value);
  dbus_message_iter_close_container(&e, &v);
  dbus_message_iter_close_container(dict, &e);
}
void entryString(DBusMessageIter* d, const char* key, const char* s) { entry(d, key, DBUS_TYPE_STRING, "s", &s); }
void entryPath(DBusMessageIter* d, const char* key, const char* s) { entry(d, key, DBUS_TYPE_OBJECT_PATH, "o", &s); }
void entryU16(DBusMessageIter* d, const char* key, uint16_t v) {
  const dbus_uint16_t x = v;
  entry(d, key, DBUS_TYPE_UINT16, "q", &x);
}
void entryU32(DBusMessageIter* d, const char* key, uint32_t v) {
  const dbus_uint32_t x = v;
  entry(d, key, DBUS_TYPE_UINT32, "u", &x);
}
void entryBool(DBusMessageIter* d, const char* key, bool b) {
  const dbus_bool_t v = b ? TRUE : FALSE;
  entry(d, key, DBUS_TYPE_BOOLEAN, "b", &v);
}
void entryStrings(DBusMessageIter* dict, const char* key, std::initializer_list<const char*> list) {
  DBusMessageIter e, v, a;
  dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &e);
  dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
  dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "as", &v);
  dbus_message_iter_open_container(&v, DBUS_TYPE_ARRAY, "s", &a);
  for (const char* s : list) dbus_message_iter_append_basic(&a, DBUS_TYPE_STRING, &s);
  dbus_message_iter_close_container(&v, &a);
  dbus_message_iter_close_container(&e, &v);
  dbus_message_iter_close_container(dict, &e);
}

// The uint16 "mtu" of an a{sv} of options (AcquireWrite / AcquireNotify).
int optionMtu(DBusMessage* m) {
  DBusMessageIter it, dict;
  if (!dbus_message_iter_init(m, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return 23;
  dbus_message_iter_recurse(&it, &dict);
  while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter e, v;
    dbus_message_iter_recurse(&dict, &e);
    const char* key = nullptr;
    dbus_message_iter_get_basic(&e, &key);
    dbus_message_iter_next(&e);
    dbus_message_iter_recurse(&e, &v);
    if (key && std::strcmp(key, "mtu") == 0 && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_UINT16) {
      dbus_uint16_t mtu = 23;
      dbus_message_iter_get_basic(&v, &mtu);
      return mtu;
    }
    dbus_message_iter_next(&dict);
  }
  return 23;
}

std::string nameFromPath(const std::string& path) {  // .../dev_AA_BB_.. -> AA:BB:..
  const size_t at = path.rfind("dev_");
  std::string s = at == std::string::npos ? path : path.substr(at + 4);
  for (char& c : s)
    if (c == '_') c = ':';
  return s;
}

struct Pending {
  BleMidi* self;
  int what;
};
void pendingDone(DBusPendingCall* call, void* data) {
  const Pending* p = static_cast<const Pending*>(data);
  DBusMessage* reply = dbus_pending_call_steal_reply(call);
  if (reply) {
    p->self->replied(p->what, reply);
    dbus_message_unref(reply);
  }
  dbus_pending_call_unref(call);
}
void pendingFree(void* data) { delete static_cast<Pending*>(data); }

DBusHandlerResult onMessage(DBusConnection*, DBusMessage* m, void* self) {
  return static_cast<DBusHandlerResult>(static_cast<BleMidi*>(self)->handle(m));
}
DBusHandlerResult onSignal(DBusConnection*, DBusMessage* m, void* self) {
  if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_SIGNAL) static_cast<BleMidi*>(self)->handle(m);
  return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

}  // namespace

BleMidi::~BleMidi() {
  if (in_ && (epoll_ >= 0 || bus_)) close(*in_);
}

bool BleMidi::open(og::platform::MidiInput& in, std::string& why) {
  (void)why;  // never refused: when Bluetooth is not there SET says why, and it is tried again
  in_ = &in;
  if (epoll_ < 0) epoll_ = epoll_create1(EPOLL_CLOEXEC);
  retryAtMs_ = -1e18;
  start();
  return true;
}

void BleMidi::start() {
  error_.clear();
  DBusError err;
  dbus_error_init(&err);
  bus_ = dbus_bus_get_private(DBUS_BUS_SYSTEM, &err);
  if (!bus_) {
    fail(std::string("D-Bus: ") + (err.message ? err.message : "no system bus"));
    dbus_error_free(&err);
    return;
  }
  dbus_connection_set_exit_on_disconnect(bus_, FALSE);
  // The adapter is there and on (a blocking call: BlueZ calls nothing of ours yet).
  {
    DBusMessage* m = dbus_message_new_method_call("org.bluez", kAdapter, kProps, "Get");
    const char* iface = "org.bluez.Adapter1";
    const char* prop = "Powered";
    dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    DBusMessage* r = dbus_connection_send_with_reply_and_block(bus_, m, 2000, &err);
    dbus_message_unref(m);
    if (!r) {
      fail("no Bluetooth (bluetoothd): " + std::string(err.message ? err.message : "?"));
      dbus_error_free(&err);
      return;
    }
    DBusMessageIter it, v;
    dbus_bool_t on = FALSE;
    if (dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
      dbus_message_iter_recurse(&it, &v);
      if (dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_BOOLEAN) dbus_message_iter_get_basic(&v, &on);
    }
    dbus_message_unref(r);
    if (!on) {
      fail("Bluetooth is off");
      return;
    }
  }
  DBusObjectPathVTable vt{};
  vt.message_function = onMessage;
  if (!dbus_connection_try_register_fallback(bus_, kRoot, &vt, this, &err)) {
    fail(std::string("D-Bus: ") + (err.message ? err.message : "objects"));
    dbus_error_free(&err);
    return;
  }
  dbus_connection_add_filter(bus_, onSignal, this, nullptr);
  dbus_bus_add_match(bus_, "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager'", nullptr);
  dbus_bus_add_match(bus_,
                     "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.Properties',"
                     "member='PropertiesChanged',arg0='org.bluez.Device1'",
                     nullptr);
  // v0.98.6.3.1: bluetoothd restarted (or gone): what we registered went with it.
  dbus_bus_add_match(bus_,
                     "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                     "member='NameOwnerChanged',arg0='org.bluez'",
                     nullptr);
  warning_ = setupMissing();
  bleConn_ = connRunning();
  if (!warning_.empty()) {
    std::printf("og_zero: BLE-MIDI: %s\n", warning_.c_str());
    std::fflush(stdout);
  }
  int fd = -1;
  if (dbus_connection_get_unix_fd(bus_, &fd) && fd >= 0) {
    busFd_ = fd;
    epoll_event ev{};
    ev.events = EPOLLIN;
    ev.data.fd = fd;
    epoll_ctl(epoll_, EPOLL_CTL_ADD, fd, &ev);
  }
  state_ = og::platform::BleStatus::Starting;
  call(dbus_message_new_method_call("org.bluez", "/", kObjMgr, "GetManagedObjects"), kObjects);
  {
    DBusMessage* m = dbus_message_new_method_call("org.bluez", "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent");
    const char* path = kAgent;
    const char* cap = "NoInputNoOutput";  // Just Works (the author's H1)
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_STRING, &cap, DBUS_TYPE_INVALID);
    call(m, kRegAgent);
  }
  advFast_ = true;
  registerApp();
  dbus_connection_flush(bus_);
  publish();
}

void BleMidi::registerApp() {
  DBusMessage* m = dbus_message_new_method_call("org.bluez", kAdapter, "org.bluez.GattManager1", "RegisterApplication");
  DBusMessageIter it, d;
  const char* path = kRoot;
  dbus_message_iter_init_append(m, &it);
  dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &path);
  dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &d);
  dbus_message_iter_close_container(&it, &d);
  call(m, kRegApp);
}

// v0.98.6.3.1: the BlueZ settings BLE-MIDI needs (scripts/zero/origenesis-ble-setup).
// Without them it still starts, but a phone is asked to pair and may be dropped.
std::string BleMidi::setupMissing() {
  bool noMidiPlugin = false;
  if (DIR* d = opendir("/proc")) {  // bluetoothd's command line (readable by anyone)
    while (dirent* e = readdir(d)) {
      if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
      std::ifstream f(std::string("/proc/") + e->d_name + "/cmdline", std::ios::binary);
      std::string cmd((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      if (cmd.find("bluetoothd") == std::string::npos) continue;
      if (cmd.find("--noplugin=midi") != std::string::npos) noMidiPlugin = true;
    }
    closedir(d);
  }
  bool noReverse = false;
  std::ifstream conf("/etc/bluetooth/main.conf");
  for (std::string line; std::getline(conf, line);) {
    if (line.rfind("ReverseServiceDiscovery", 0) == 0 && line.find("false") != std::string::npos) noReverse = true;
  }
  if (noMidiPlugin && noReverse) return {};
  return "BlueZ settings not installed (extra Bluetooth setup required)";
}

// v0.98.12.1: checks whether origenesis-ble-conn is running so SET > MIDI > BLE
// only enables BLE LATENCY and writes the latency hint when the helper exists.
bool BleMidi::connRunning() {
  DIR* d = opendir("/proc");
  if (!d) return false;
  bool found = false;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
    std::ifstream f(std::string("/proc/") + e->d_name + "/cmdline", std::ios::binary);
    std::string cmd((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    size_t pos = 0;
    while (pos < cmd.size()) {
      const size_t nul = cmd.find('\0', pos);
      const size_t end = nul == std::string::npos ? cmd.size() : nul;
      const size_t len = end - pos;
      if (len >= 19 && cmd.compare(end - 19, 19, "origenesis-ble-conn") == 0 &&
          (len == 19 || cmd[end - 20] == '/')) {
        found = true;
        break;
      }
      if (nul == std::string::npos) break;
      pos = nul + 1;
    }
    if (found) break;
  }
  closedir(d);
  return found;
}

void BleMidi::fail(const std::string& error) {
  std::printf("og_zero: BLE-MIDI: %s\n", error.c_str());
  std::fflush(stdout);
  stop(false);
  state_ = og::platform::BleStatus::Failed;
  error_ = error;
  retryAtMs_ = monoMs() + kRetryMs;
  publish();
}

void BleMidi::stop(bool disconnect) {
  if (bus_ && disconnect && !peer_.empty()) {  // the phone is let go (it would stay connected to BlueZ)
    DBusMessage* m = dbus_message_new_method_call("org.bluez", peer_.c_str(), kDevIf, "Disconnect");
    dbus_connection_send(bus_, m, nullptr);
    dbus_message_unref(m);
  }
  dropPeer();
  if (bus_) {
    dbus_connection_flush(bus_);
    if (busFd_ >= 0 && epoll_ >= 0) epoll_ctl(epoll_, EPOLL_CTL_DEL, busFd_, nullptr);
    busFd_ = -1;
    DBusConnection* b = bus_;
    bus_ = nullptr;  // replies still pending are dropped (pendingDone is not called after this)
    dbus_connection_close(b);  // BlueZ forgets the application, the advertisement and the agent
    dbus_connection_unref(b);
  }
  devices_.clear();
  advertising_ = advBusy_ = appRegistered_ = false;
  latencyTold_ = -1;
}

void BleMidi::close(og::platform::MidiInput& in) {
  if (epoll_ < 0 && !bus_) return;  // closed already (the thread, then the destructor)
  in_ = &in;
  flush();
  stop(true);
  if (epoll_ >= 0) ::close(epoll_);
  epoll_ = -1;
  state_ = og::platform::BleStatus::Off;
  error_.clear();
  publish();  // says "BLE-MIDI off"
}

void BleMidi::call(DBusMessage* m, int what) {
  if (!m || !bus_) {
    if (m) dbus_message_unref(m);
    return;
  }
  DBusPendingCall* pc = nullptr;
  if (dbus_connection_send_with_reply(bus_, m, &pc, 10000) && pc)
    dbus_pending_call_set_notify(pc, pendingDone, new Pending{this, what}, pendingFree);
  dbus_message_unref(m);
}

void BleMidi::replied(int what, DBusMessage* r) {
  if (!bus_) return;
  const bool error = dbus_message_get_type(r) == DBUS_MESSAGE_TYPE_ERROR;
  const char* name = error ? dbus_message_get_error_name(r) : nullptr;
  std::string text;
  if (error) {
    const char* msg = nullptr;
    dbus_message_get_args(r, nullptr, DBUS_TYPE_STRING, &msg, DBUS_TYPE_INVALID);
    text = std::string(name ? name : "?") + (msg ? std::string(": ") + msg : std::string());
  }
  switch (what) {
    case kObjects:
      if (!error) bluezObjects(r);
      break;
    case kRegAgent:
      if (error) {
        std::printf("og_zero: BLE-MIDI: agent: %s\n", text.c_str());
      } else {
        DBusMessage* m = dbus_message_new_method_call("org.bluez", "/org/bluez", "org.bluez.AgentManager1", "RequestDefaultAgent");
        const char* path = kAgent;
        dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
        call(m, kDefaultAgent);
      }
      break;
    case kDefaultAgent:
      if (error) std::printf("og_zero: BLE-MIDI: default agent: %s\n", text.c_str());
      break;
    case kRegApp:
      if (error && fixedHandles_) {  // the fixed handles are taken: let BlueZ choose (phones re-discover)
        std::printf("og_zero: BLE-MIDI: fixed handles refused (%s), registering without them\n", text.c_str());
        fixedHandles_ = false;
        registerApp();
        break;
      }
      if (error) {
        fail("GATT: " + text);
        return;
      }
      appRegistered_ = true;
      std::printf("og_zero: BLE-MIDI service registered%s\n", fixedHandles_ ? " (handles 0x0200-0x0203)" : "");
      break;
    case kRegAdv:
      advBusy_ = false;
      if (error && !(name && std::strcmp(name, "org.bluez.Error.AlreadyExists") == 0)) {
        std::printf("og_zero: BLE-MIDI: advertising: %s\n", text.c_str());
        error_ = "advertising: " + text;
      } else {
        advertising_ = true;
        advSinceMs_ = monoMs();
        error_.clear();
      }
      break;
    case kUnregAdv:
      advBusy_ = false;
      advertising_ = false;
      break;
    case kRemove:
      if (error) std::printf("og_zero: BLE-MIDI: forget: %s\n", text.c_str());
      break;
    default: break;
  }
  std::fflush(stdout);
  update();
}

int BleMidi::handle(DBusMessage* m) {
  const char* iface = dbus_message_get_interface(m);
  const char* member = dbus_message_get_member(m);
  const char* pathC = dbus_message_get_path(m);
  if (!iface || !member || !pathC) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  const std::string path = pathC;
  auto is = [&](const char* i, const char* mem) { return std::strcmp(iface, i) == 0 && std::strcmp(member, mem) == 0; };

  if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_SIGNAL) {
    if (is(kObjMgr, "InterfacesAdded")) interfacesAdded(m);
    else if (is(kObjMgr, "InterfacesRemoved")) interfacesRemoved(m);
    else if (is(kProps, "PropertiesChanged")) propertiesChanged(m);
    else if (is("org.freedesktop.DBus", "NameOwnerChanged")) {  // bluetoothd restarted or gone
      restartDue_ = true;
      restartAtMs_ = monoMs() + 1500.0;  // let the new bluetoothd come up
    }
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  DBusMessage* reply = nullptr;
  auto props = [&](DBusMessageIter* d, const std::string& obj) {
    if (obj == kSvc) {
      entryString(d, "UUID", kMidiService);
      entryBool(d, "Primary", true);
      // v0.98.6.3.1: the same handles every time (a phone that remembers them
      // finds them again after og_zero or bluetoothd restart).
      if (fixedHandles_) entryU16(d, "Handle", kSvcHandle);
    } else if (obj == kChr) {
      entryString(d, "UUID", kMidiIo);
      entryPath(d, "Service", kSvc);
      // v0.98.6.3.1: not encrypted (the author's decision, as MORPHASE): no
      // pairing, so no pairing records that can disagree on the next connection.
      entryStrings(d, "Flags", {"read", "write-without-response", "write", "notify"});
      entryBool(d, "WriteAcquired", writeFd_ >= 0);
      entryBool(d, "NotifyAcquired", notifyFd_ >= 0);
      if (fixedHandles_) entryU16(d, "Handle", kSvcHandle + 2);  // the value (its declaration is one below)
    } else if (obj == kAdv) {
      entryString(d, "Type", "peripheral");
      entryStrings(d, "ServiceUUIDs", {kMidiService});
      entryString(d, "LocalName", og::config::kProductName);
      entryBool(d, "Discoverable", true);
      // v0.98.6.3.1: 20-30 ms for the first 30 s after it starts or a phone
      // leaves (a phone finds it in 2-3 s), then 152.5-211.25 ms (Apple's
      // accessory guideline values) to spare the battery.
      entryU32(d, "MinInterval", advFast_ ? 20 : 153);
      entryU32(d, "MaxInterval", advFast_ ? 30 : 211);
    }
  };
  if (path == kRoot && is(kObjMgr, "GetManagedObjects")) {
    reply = dbus_message_new_method_return(m);
    DBusMessageIter it, objs;
    dbus_message_iter_init_append(reply, &it);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{oa{sa{sv}}}", &objs);
    for (const char* obj : {kSvc, kChr}) {
      DBusMessageIter e, ifs, ie, d;
      dbus_message_iter_open_container(&objs, DBUS_TYPE_DICT_ENTRY, nullptr, &e);
      dbus_message_iter_append_basic(&e, DBUS_TYPE_OBJECT_PATH, &obj);
      dbus_message_iter_open_container(&e, DBUS_TYPE_ARRAY, "{sa{sv}}", &ifs);
      dbus_message_iter_open_container(&ifs, DBUS_TYPE_DICT_ENTRY, nullptr, &ie);
      const char* name = obj == kSvc ? kSvcIf : kChrIf;
      dbus_message_iter_append_basic(&ie, DBUS_TYPE_STRING, &name);
      dbus_message_iter_open_container(&ie, DBUS_TYPE_ARRAY, "{sv}", &d);
      props(&d, obj);
      dbus_message_iter_close_container(&ie, &d);
      dbus_message_iter_close_container(&ifs, &ie);
      dbus_message_iter_close_container(&e, &ifs);
      dbus_message_iter_close_container(&objs, &e);
    }
    dbus_message_iter_close_container(&it, &objs);
  } else if (is(kProps, "GetAll") && (path == kSvc || path == kChr || path == kAdv)) {
    reply = dbus_message_new_method_return(m);
    DBusMessageIter it, d;
    dbus_message_iter_init_append(reply, &it);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &d);
    props(&d, path);
    dbus_message_iter_close_container(&it, &d);
  } else if (path == kChr && std::strcmp(iface, kChrIf) == 0) {
    if (is(kChrIf, "ReadValue")) {  // BLE-MIDI: a read returns no payload
      reply = dbus_message_new_method_return(m);
      DBusMessageIter it, a;
      dbus_message_iter_init_append(reply, &it);
      dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "y", &a);
      dbus_message_iter_close_container(&it, &a);
    } else if (is(kChrIf, "WriteValue")) {
      DBusMessageIter it, a;
      if (dbus_message_iter_init(m, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&it, &a);
        const uint8_t* p = nullptr;
        int n = 0;
        dbus_message_iter_get_fixed_array(&a, &p, &n);
        if (p && n > 0) peerData(p, n);
      }
      reply = dbus_message_new_method_return(m);
    } else if (is(kChrIf, "AcquireWrite") || is(kChrIf, "AcquireNotify")) {
      const bool write = std::strcmp(member, "AcquireWrite") == 0;
      int sv[2];
      if (!dbus_connection_can_send_type(bus_, DBUS_TYPE_UNIX_FD) ||
          socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sv) < 0) {
        reply = dbus_message_new_error(m, "org.bluez.Error.Failed", "no socket");
      } else {
        int& mine = write ? writeFd_ : notifyFd_;
        closeSocket(mine);
        mine = sv[0];
        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = mine;
        epoll_ctl(epoll_, EPOLL_CTL_ADD, mine, &ev);
        const dbus_uint16_t mtu = static_cast<dbus_uint16_t>(optionMtu(m));
        if (!write) writer_.setMax(mtu - 3);
        reply = dbus_message_new_method_return(m);
        dbus_message_append_args(reply, DBUS_TYPE_UNIX_FD, &sv[1], DBUS_TYPE_UINT16, &mtu, DBUS_TYPE_INVALID);
        ::close(sv[1]);  // libdbus sends a copy
        std::printf("og_zero: BLE-MIDI %s (MTU %d)\n", write ? "receiving" : "sending", mtu);
        std::fflush(stdout);
        update();  // a write can come before BlueZ said the device is connected
      }
    } else if (is(kChrIf, "StartNotify") || is(kChrIf, "StopNotify")) {
      notifying_ = std::strcmp(member, "StartNotify") == 0;
      reply = dbus_message_new_method_return(m);
    } else if (is(kChrIf, "Confirm")) {
      reply = dbus_message_new_method_return(m);
    }
  } else if (path == kAdv && is(kAdvIf, "Release")) {
    advertising_ = false;
    reply = dbus_message_new_method_return(m);
  } else if (path == kAgent && std::strcmp(iface, kAgentIf) == 0) {
    // Just Works: every request is accepted (an agent is there only while BLE MIDI is on).
    reply = dbus_message_new_method_return(m);
    if (std::strcmp(member, "RequestPinCode") == 0) {
      const char* pin = "0000";
      dbus_message_append_args(reply, DBUS_TYPE_STRING, &pin, DBUS_TYPE_INVALID);
    } else if (std::strcmp(member, "RequestPasskey") == 0) {
      const dbus_uint32_t key = 0;
      dbus_message_append_args(reply, DBUS_TYPE_UINT32, &key, DBUS_TYPE_INVALID);
    } else if (std::strcmp(member, "RequestConfirmation") == 0 || std::strcmp(member, "RequestAuthorization") == 0) {
      std::printf("og_zero: BLE-MIDI pairing (%s)\n", member);
      std::fflush(stdout);
    }
  }
  if (!reply) reply = dbus_message_new_error(m, DBUS_ERROR_UNKNOWN_METHOD, member);
  if (bus_) dbus_connection_send(bus_, reply, nullptr);
  dbus_message_unref(reply);
  return DBUS_HANDLER_RESULT_HANDLED;
}

// --- BlueZ's devices ---

void BleMidi::deviceProps(const std::string& path, DBusMessageIter* dict) {
  if (path.rfind(std::string(kAdapter) + "/dev_", 0) != 0) return;
  Device& d = devices_[path];
  if (d.name.empty()) d.name = nameFromPath(path);
  while (dbus_message_iter_get_arg_type(dict) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter e, v;
    dbus_message_iter_recurse(dict, &e);
    const char* key = nullptr;
    dbus_message_iter_get_basic(&e, &key);
    dbus_message_iter_next(&e);
    dbus_message_iter_recurse(&e, &v);
    const int t = dbus_message_iter_get_arg_type(&v);
    if (key && t == DBUS_TYPE_STRING && std::strcmp(key, "Alias") == 0) {
      const char* s = nullptr;
      dbus_message_iter_get_basic(&v, &s);
      if (s && *s) d.name = s;
    } else if (key && t == DBUS_TYPE_BOOLEAN) {
      dbus_bool_t b = FALSE;
      dbus_message_iter_get_basic(&v, &b);
      if (std::strcmp(key, "Connected") == 0) d.connected = b;
      else if (std::strcmp(key, "Paired") == 0 || std::strcmp(key, "Bonded") == 0) d.paired = d.paired || b;
    }
    dbus_message_iter_next(dict);
  }
}

void BleMidi::bluezObjects(DBusMessage* r) {
  DBusMessageIter it, objs;
  if (!dbus_message_iter_init(r, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return;
  dbus_message_iter_recurse(&it, &objs);
  while (dbus_message_iter_get_arg_type(&objs) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter e, ifs;
    dbus_message_iter_recurse(&objs, &e);
    const char* path = nullptr;
    dbus_message_iter_get_basic(&e, &path);
    dbus_message_iter_next(&e);
    dbus_message_iter_recurse(&e, &ifs);
    while (dbus_message_iter_get_arg_type(&ifs) == DBUS_TYPE_DICT_ENTRY) {
      DBusMessageIter ie, d;
      dbus_message_iter_recurse(&ifs, &ie);
      const char* name = nullptr;
      dbus_message_iter_get_basic(&ie, &name);
      dbus_message_iter_next(&ie);
      dbus_message_iter_recurse(&ie, &d);
      if (path && name && std::strcmp(name, kDevIf) == 0) deviceProps(path, &d);
      dbus_message_iter_next(&ifs);
    }
    dbus_message_iter_next(&objs);
  }
}

void BleMidi::interfacesAdded(DBusMessage* m) {
  DBusMessageIter it, ifs;
  if (!dbus_message_iter_init(m, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_OBJECT_PATH) return;
  const char* path = nullptr;
  dbus_message_iter_get_basic(&it, &path);
  dbus_message_iter_next(&it);
  if (dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return;
  dbus_message_iter_recurse(&it, &ifs);
  while (dbus_message_iter_get_arg_type(&ifs) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter ie, d;
    dbus_message_iter_recurse(&ifs, &ie);
    const char* name = nullptr;
    dbus_message_iter_get_basic(&ie, &name);
    dbus_message_iter_next(&ie);
    dbus_message_iter_recurse(&ie, &d);
    if (path && name && std::strcmp(name, kDevIf) == 0) deviceProps(path, &d);
    dbus_message_iter_next(&ifs);
  }
  update();
}

void BleMidi::interfacesRemoved(DBusMessage* m) {
  DBusMessageIter it, a;
  if (!dbus_message_iter_init(m, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_OBJECT_PATH) return;
  const char* path = nullptr;
  dbus_message_iter_get_basic(&it, &path);
  dbus_message_iter_next(&it);
  if (!path || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return;
  dbus_message_iter_recurse(&it, &a);
  while (dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_STRING) {
    const char* name = nullptr;
    dbus_message_iter_get_basic(&a, &name);
    if (name && std::strcmp(name, kDevIf) == 0) devices_.erase(path);
    dbus_message_iter_next(&a);
  }
  update();
}

void BleMidi::propertiesChanged(DBusMessage* m) {
  DBusMessageIter it, d;
  const char* path = dbus_message_get_path(m);
  if (!path || !dbus_message_iter_init(m, &it)) return;
  dbus_message_iter_next(&it);  // the interface (arg0='org.bluez.Device1')
  if (dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return;
  dbus_message_iter_recurse(&it, &d);
  deviceProps(path, &d);
  update();
}

// --- the peer, the advertising, SET ---

void BleMidi::dropPeer() {
  if (peer_.empty()) return;
  closeSocket(writeFd_);
  closeSocket(notifyFd_);
  notifying_ = false;
  reader_.reset();
  (void)writer_.take();
  if (in_) {
    if (source_ >= 0) in_->removeSource(source_);
    if (dest_ >= 0) in_->removeDestination(dest_);
  }
  source_ = dest_ = -1;
  std::printf("og_zero: BLE-MIDI disconnected\n");
  std::fflush(stdout);
  peer_.clear();
  advFast_ = true;  // found again quickly
}

void BleMidi::update() {
  if (!bus_) return;
  if (!peer_.empty()) {
    auto it = devices_.find(peer_);
    if (it == devices_.end() || !it->second.connected) dropPeer();
  }
  if (peer_.empty()) {
    for (const auto& [path, d] : devices_) {
      if (!d.connected) continue;
      peer_ = path;  // one device at a time (the author's H3): the advertising stops below
      // v0.98.6.3.1: the port is "BLE" whoever connects (unpaired phones
      // change their address each time; SET's IN / OUT PORT stay right).
      // SET is told the peer's name first (the notice shows it).
      state_ = og::platform::BleStatus::Connected;
      publish();
      if (in_) {
        source_ = in_->addSource("BLE", "BLE");
        dest_ = in_->addDestination("BLE", "BLE", this, 0);
      }
      std::printf("og_zero: BLE-MIDI connected: %s\n", d.name.c_str());
      std::fflush(stdout);
      break;
    }
  }
  // Advertise while nothing is connected (the phone reconnects to it too: H7).
  const bool want = appRegistered_ && peer_.empty();
  if (want != advertising_ && !advBusy_) {
    DBusMessage* m = dbus_message_new_method_call("org.bluez", kAdapter, "org.bluez.LEAdvertisingManager1",
                                                  want ? "RegisterAdvertisement" : "UnregisterAdvertisement");
    DBusMessageIter it, d;
    const char* path = kAdv;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &path);
    if (want) {
      dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &d);
      dbus_message_iter_close_container(&it, &d);
    }
    advBusy_ = true;
    call(m, want ? kRegAdv : kUnregAdv);
  }
  if (!peer_.empty()) state_ = og::platform::BleStatus::Connected;
  else if (advertising_) state_ = og::platform::BleStatus::Waiting;
  else state_ = og::platform::BleStatus::Starting;
  publish();
}

void BleMidi::publish() {
  if (!in_) return;
  og::platform::BleStatus s;
  s.state = state_;
  s.error = error_;
  if (!peer_.empty()) {
    auto it = devices_.find(peer_);
    s.peer = it != devices_.end() ? it->second.name : nameFromPath(peer_);
  }
  s.warning = warning_;
  s.bleConn = bleConn_;
  const std::string key = std::to_string(static_cast<int>(s.state)) + "|" + s.peer + "|" + s.error + "|" + s.warning +
                          "|" + (s.bleConn ? "1" : "0");
  if (key == published_) return;
  if (s.state != publishedState_) {
    static const char* const kNames[] = {"off", "starting", "waiting (advertising)", "connected", "failed"};
    if (s.state >= 0 && s.state <= 4) std::printf("og_zero: BLE-MIDI %s\n", kNames[s.state]);
    std::fflush(stdout);
    publishedState_ = s.state;
  }
  published_ = key;
  in_->setBleStatus(s);
}

// --- reading and sending ---

void BleMidi::peerData(const uint8_t* p, int n) {
  if (source_ < 0) update();
  if (source_ < 0 || !in_) return;
  reader_.packet(p, n, [&](uint8_t st, uint8_t d1, uint8_t d2) { in_->message(source_, st, d1, d2, nowMs_); });
}

void BleMidi::closeSocket(int& fd) {
  if (fd < 0) return;
  if (epoll_ >= 0) epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, nullptr);
  ::close(fd);
  fd = -1;
}

void BleMidi::dispatch() {
  if (!bus_) return;
  dbus_connection_read_write(bus_, 0);
  while (bus_ && dbus_connection_dispatch(bus_) == DBUS_DISPATCH_DATA_REMAINS) {
  }
  if (bus_ && !dbus_connection_get_is_connected(bus_)) {
    fail("D-Bus closed");
    return;
  }
  if (bus_) dbus_connection_flush(bus_);
}

void BleMidi::read(og::platform::MidiInput& in, double nowMs) {
  in_ = &in;
  nowMs_ = nowMs;
  if (epoll_ < 0) return;
  epoll_event ev[8];
  const int n = epoll_wait(epoll_, ev, 8, 0);
  for (int k = 0; k < n; ++k) {
    const int fd = ev[k].data.fd;
    if (fd == writeFd_ && writeFd_ >= 0) {
      uint8_t buf[520];
      for (;;) {
        const ssize_t r = ::recv(writeFd_, buf, sizeof buf, MSG_DONTWAIT);
        if (r > 0) {
          peerData(buf, static_cast<int>(r));
          continue;
        }
        if (r == 0) closeSocket(writeFd_);  // BlueZ let go (the phone went)
        break;
      }
    } else if (fd == notifyFd_ && notifyFd_ >= 0) {
      uint8_t buf[8];
      if (::recv(notifyFd_, buf, sizeof buf, MSG_DONTWAIT) == 0 || (ev[k].events & (EPOLLHUP | EPOLLERR)))
        closeSocket(notifyFd_);  // the phone stopped listening
    }
  }
  dispatch();
}

void BleMidi::send(int, const uint8_t* bytes, int n) {
  // v0.98.6.3.1: also without AcquireNotify / StartNotify: a phone that
  // enabled notifications before need not do it again on this connection, and
  // BlueZ passes a Value change on to every device that has them on.
  if (peer_.empty()) return;
  const double ms = monoMs();
  sentMs_ = ms;
  if (!writer_.add(bytes, n, ms)) {
    flush();
    writer_.add(bytes, n, ms);
  }
}

void BleMidi::flush() {
  if (writer_.empty()) return;
  const std::vector<uint8_t> p = writer_.take();
  if (notifyFd_ >= 0) {
    (void)!::send(notifyFd_, p.data(), p.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
  } else if (bus_) {
    DBusMessage* m = dbus_message_new_signal(kChr, kProps, "PropertiesChanged");
    DBusMessageIter it, d, e, v, a, inv;
    const char* iface = kChrIf;
    const char* key = "Value";
    const uint8_t* data = p.data();
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &iface);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &d);
    dbus_message_iter_open_container(&d, DBUS_TYPE_DICT_ENTRY, nullptr, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "ay", &v);
    dbus_message_iter_open_container(&v, DBUS_TYPE_ARRAY, "y", &a);
    dbus_message_iter_append_fixed_array(&a, DBUS_TYPE_BYTE, &data, static_cast<int>(p.size()));
    dbus_message_iter_close_container(&v, &a);
    dbus_message_iter_close_container(&e, &v);
    dbus_message_iter_close_container(&d, &e);
    dbus_message_iter_close_container(&it, &d);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "s", &inv);
    dbus_message_iter_close_container(&it, &inv);
    dbus_connection_send(bus_, m, nullptr);
    dbus_message_unref(m);
    dbus_connection_flush(bus_);
  }
}

// v0.98.6.3.1: BLE LATENCY for origenesis-ble-conn (root), which reads
// $XDG_RUNTIME_DIR/origenesis-ble-latency of og_zero's user: "low" (leave the
// phone's 7.5 ms) or "stable" (ask for 15 ms). Written whole (a new file
// renamed over the old one); only when it changes.
void BleMidi::tellLatency(bool low) {
  if (!bleConn_) return;  // v0.98.12.1: nothing reads the file without origenesis-ble-conn
  if (latencyTold_ == (low ? 1 : 0)) return;
  latencyTold_ = low ? 1 : 0;
  const char* dir = std::getenv("XDG_RUNTIME_DIR");
  if (!dir || !*dir) return;
  const std::string path = std::string(dir) + "/origenesis-ble-latency";
  const std::string tmp = path + ".new";
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
  if (fd < 0) return;
  const char* text = low ? "low\n" : "stable\n";
  (void)!::write(fd, text, std::strlen(text));
  ::close(fd);
  if (std::rename(tmp.c_str(), path.c_str()) == 0) {
    std::printf("og_zero: BLE-MIDI latency %s\n", low ? "LOW (7.5 ms)" : "STABLE (15 ms)");
    std::fflush(stdout);
  }
}

void BleMidi::service(og::platform::MidiInput& in, double nowMs) {
  in_ = &in;
  nowMs_ = nowMs;
  const double now = monoMs();
  tellLatency(in.bleLowLatency());
  if (!bus_) {
    if (state_ == og::platform::BleStatus::Failed && now >= retryAtMs_) start();  // Bluetooth may be back
    return;
  }
  if (restartDue_ && now >= restartAtMs_) {  // v0.98.6.3.1: bluetoothd restarted: register again
    restartDue_ = false;
    std::printf("og_zero: BLE-MIDI: bluetoothd restarted, registering again\n");
    std::fflush(stdout);
    stop(false);
    start();
    return;
  }
  // v0.98.6.3.1: the short advertising interval for 30 s, then the longer one.
  if (advertising_ && advFast_ && !advBusy_ && now - advSinceMs_ > kAdvFastMs) {
    advFast_ = false;
    DBusMessage* m = dbus_message_new_method_call("org.bluez", kAdapter, "org.bluez.LEAdvertisingManager1", "UnregisterAdvertisement");
    const char* path = kAdv;
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
    advBusy_ = true;
    call(m, kUnregAdv);  // update() registers it again with the longer interval
  }
  // v0.98.6.3.1: while a phone is connected and nothing else went out
  // for 250 ms, Active Sensing (FE): the link stayed up longer when never idle
  // (42 min with the ARP and FE; 7 min idle without; SPEC 19 #120).
  if (!peer_.empty() && now - sentMs_ >= 250.0) {
    const uint8_t fe = 0xFE;
    send(0, &fe, 1);
  }
  flush();
  if (dbus_connection_get_dispatch_status(bus_) == DBUS_DISPATCH_DATA_REMAINS) dispatch();
  if (bus_) dbus_connection_flush(bus_);
}

}  // namespace og::zero
