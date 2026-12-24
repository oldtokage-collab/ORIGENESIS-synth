// v0.98.12.1: memlock (libm priority + trimming og_zero trailing unwind
// sections with fallback when headers cannot be read) and BLE-MIDI (bleConn
// flag, BLE LATENCY disabled without setup, Store-friendly strings in 4 langs).
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "midi_input.h"
#include "synth.h"
#include "test.h"
#include "../platform/zero/memlock_elf.h"
#include "../platform/zero/memlock_plan.h"

using namespace og;
using og::platform::BleStatus;
using og::platform::MidiInput;
using og::ui::Key;
using og::ui::MidiRouter;

namespace {

void writeLe16(std::vector<uint8_t>& b, size_t off, uint16_t v) {
  b[off + 0] = static_cast<uint8_t>(v & 0xffu);
  b[off + 1] = static_cast<uint8_t>((v >> 8) & 0xffu);
}

void writeLe32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
  for (int i = 0; i < 4; ++i) b[off + static_cast<size_t>(i)] = static_cast<uint8_t>((v >> (8 * i)) & 0xffu);
}

void writeLe64(std::vector<uint8_t>& b, size_t off, uint64_t v) {
  for (int i = 0; i < 8; ++i) b[off + static_cast<size_t>(i)] = static_cast<uint8_t>((v >> (8 * i)) & 0xffu);
}

struct FakeSec {
  std::string name;
  uint64_t addr;
  uint64_t size;
  uint64_t flags = 0x2;  // SHF_ALLOC
  uint32_t type = 1;     // SHT_PROGBITS
};

// Builds a minimal ELF64 little-endian image containing only the header,
// .shstrtab, and section header table for unit-testing trimElfUnwindTail().
std::string makeFakeElf64(const std::vector<FakeSec>& secs, bool dropShdr = false) {
  std::string strtab(1, '\0');
  std::vector<uint32_t> nameOffs;
  nameOffs.push_back(0);  // section 0 (SHT_NULL)
  for (const FakeSec& s : secs) {
    nameOffs.push_back(static_cast<uint32_t>(strtab.size()));
    strtab += s.name;
    strtab.push_back('\0');
  }
  const uint32_t shstrNameOff = static_cast<uint32_t>(strtab.size());
  strtab += ".shstrtab";
  strtab.push_back('\0');

  const uint16_t shnum = static_cast<uint16_t>(secs.size() + 2);  // null + secs + .shstrtab
  const uint16_t shstrndx = static_cast<uint16_t>(shnum - 1);
  const size_t strOff = 64;
  const size_t shOff = (strOff + strtab.size() + 7) & ~size_t(7);
  const size_t total = shOff + static_cast<size_t>(shnum) * 64;

  std::vector<uint8_t> buf(total, 0);
  buf[0] = 0x7f;
  buf[1] = 'E';
  buf[2] = 'L';
  buf[3] = 'F';
  buf[4] = 2;  // ELFCLASS64
  buf[5] = 1;  // ELFDATA2LSB
  buf[6] = 1;  // EV_CURRENT
  if (!dropShdr) {
    writeLe64(buf, 40, shOff);
    writeLe16(buf, 58, 64);
    writeLe16(buf, 60, shnum);
    writeLe16(buf, 62, shstrndx);
  }
  std::memcpy(buf.data() + strOff, strtab.data(), strtab.size());

  auto putSec = [&](uint16_t idx, uint32_t name, uint32_t type, uint64_t flags, uint64_t addr, uint64_t off, uint64_t sz) {
    const size_t o = shOff + static_cast<size_t>(idx) * 64;
    writeLe32(buf, o + 0, name);
    writeLe32(buf, o + 4, type);
    writeLe64(buf, o + 8, flags);
    writeLe64(buf, o + 16, addr);
    writeLe64(buf, o + 24, off);
    writeLe64(buf, o + 32, sz);
  };
  putSec(0, 0, 0, 0, 0, 0, 0);
  for (size_t i = 0; i < secs.size(); ++i)
    putSec(static_cast<uint16_t>(i + 1), nameOffs[i + 1], secs[i].type, secs[i].flags, secs[i].addr, 0, secs[i].size);
  putSec(shstrndx, shstrNameOff, 3 /*SHT_STRTAB*/, 0, 0, strOff, strtab.size());

  return std::string(reinterpret_cast<const char*>(buf.data()), buf.size());
}

ui::Fonts& testFonts() {
  static ui::Fonts f;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

void tap(ui::App& app, ui::Input& in, Key k, uint8_t mods, double& ms) {
  std::vector<ui::KeyAction> a;
  if (mods & ui::ModShift) in.keyDown(Key::Shift, ms, a);
  in.keyDown(k, ms, a);
  ms += 30.0;
  in.keyUp(k, ms, a);
  if (mods & ui::ModShift) in.keyUp(Key::Shift, ms, a);
  ms += 30.0;
  for (const ui::KeyAction& ev : a) app.handle(ev, ms);
}

}  // namespace

TEST(memlock, libm_ranks_before_libc) {
  const int rM = og::zero::memlockLibraryRank("libm.so.6");
  const int rC = og::zero::memlockLibraryRank("libc.so.6");
  const int rA = og::zero::memlockLibraryRank("libasound.so.2");
  const int rL = og::zero::memlockLibraryRank("ld-linux-aarch64.so.1");
  CHECK(rM >= 0);
  CHECK(rM < rC);
  CHECK(rC < rA);
  CHECK(rA < rL);
  CHECK(og::zero::memlockLibraryRank("libdbus-1.so.3") < 0);
}

TEST(memlock, trims_trailing_unwind_sections) {
  // Mirrors og_zero's real PT_LOAD[0] layout (v0.98.11.9 aarch64).
  const std::string elf = makeFakeElf64({
      {".text", 0x030e40, 0x41f50c, 0x6 /*ALLOC|EXEC*/},
      {".rodata", 0x450360, 0x02dde0, 0x2},
      {".eh_frame_hdr", 0x47e140, 0x013324, 0x2},
      {".eh_frame", 0x491468, 0x076784, 0x2},
      {".gcc_except_table", 0x507bec, 0x01af89, 0x2},
      {".data", 0x550000, 0x0008d8, 0x3},  // outside PT_LOAD[0]
  });
  std::istringstream in(elf, std::ios::binary);
  const uint64_t trimmed = og::zero::trimElfUnwindTail(in, 0x0, 0x522b75);
  CHECK(trimmed == 0x47e140u);
}

TEST(memlock, fallback_when_headers_unreadable_or_unexpected) {
  constexpr uint64_t kOrig = 0x522b75;
  // Missing file path.
  CHECK(og::zero::trimElfUnwindTailFile("/nonexistent/path/og_zero_missing", 0, kOrig) == kOrig);
  // Empty and truncated streams.
  {
    std::istringstream empty("", std::ios::binary);
    CHECK(og::zero::trimElfUnwindTail(empty, 0, kOrig) == kOrig);
    std::istringstream tiny("short", std::ios::binary);
    CHECK(og::zero::trimElfUnwindTail(tiny, 0, kOrig) == kOrig);
  }
  // Bad magic / ELF32 / big-endian.
  {
    std::string bad = makeFakeElf64({{".text", 0x1000, 0x2000}, {".eh_frame", 0x3000, 0x1000}});
    bad[0] = 'X';
    std::istringstream in1(bad, std::ios::binary);
    CHECK(og::zero::trimElfUnwindTail(in1, 0, 0x4000) == 0x4000u);

    std::string elf32 = makeFakeElf64({{".text", 0x1000, 0x2000}, {".eh_frame", 0x3000, 0x1000}});
    elf32[4] = 1;  // ELFCLASS32
    std::istringstream in2(elf32, std::ios::binary);
    CHECK(og::zero::trimElfUnwindTail(in2, 0, 0x4000) == 0x4000u);

    std::string be = makeFakeElf64({{".text", 0x1000, 0x2000}, {".eh_frame", 0x3000, 0x1000}});
    be[5] = 2;  // ELFDATA2MSB
    std::istringstream in3(be, std::ios::binary);
    CHECK(og::zero::trimElfUnwindTail(in3, 0, 0x4000) == 0x4000u);
  }
  // Stripped section headers (e_shoff == 0, e_shnum == 0).
  {
    const std::string stripped = makeFakeElf64({{".text", 0x1000, 0x2000}, {".eh_frame", 0x3000, 0x1000}}, true);
    std::istringstream in(stripped, std::ios::binary);
    CHECK(og::zero::trimElfUnwindTail(in, 0, 0x4000) == 0x4000u);
  }
  // Non-trailing unwind section (code/data placed after .eh_frame must never be dropped).
  {
    const std::string interleaved = makeFakeElf64({
        {".text", 0x1000, 0x2000},
        {".eh_frame", 0x3000, 0x1000},
        {".rodata", 0x4000, 0x1000},
    });
    std::istringstream in(interleaved, std::ios::binary);
    CHECK(og::zero::trimElfUnwindTail(in, 0, 0x5000) == 0x5000u);
  }
}

TEST(memlock, eight_mib_budget_fits_libm_libc_ld_and_engine) {
  constexpr uint64_t kLimit = 8u * 1024u * 1024u;
  constexpr uint64_t kReserve = 512u * 1024u;
  const uint64_t page = 4096u;
  auto roundUp = [page](uint64_t n) { return (n + page - 1) & ~(page - 1); };
  const uint64_t ogCode = roundUp(0x47e140u);  // trimmed PT_LOAD[0]
  const uint64_t ogData = 225280u;             // PT_LOAD[1]
  const uint64_t libm = 581632u;
  const uint64_t libc = 1687552u;
  const uint64_t ld = 163840u;
  const uint64_t used = ogCode + ogData + libm + libc + ld;
  CHECK(used + kReserve <= kLimit);
  // Leaves room for Engine core (*this ~289 KB) too.
  CHECK(kLimit - kReserve - used >= 300u * 1024u);
}

TEST(memlock, lock_plan_prioritizes_audio_and_libs_before_heap_and_ui) {
  using namespace og::zero;
  constexpr uintptr_t kPage = 4096;
  constexpr size_t kBudget = 7680u * 1024u;  // 8 MiB - 512 KiB reserve = 7.5 MiB

  auto bytesFor = [](const std::vector<std::pair<std::string, size_t>>& v, const char* what) -> size_t {
    for (const auto& p : v)
      if (p.first == what) return p.second;
    return 0;
  };
  auto covers = [](const std::vector<LockSpan>& spans, uintptr_t lo, uintptr_t hi) -> bool {
    return subtractLockSpans({{lo, hi}}, spans).empty();
  };

  // Layout mirroring the device (og-clean, Debian 13, 0.99.11+store1):
  // og_zero code (trimmed at .eh_frame_hdr 0x61c9c0 -> 0x61d000, pinned .plt+.text.og_rt 0x34000..0xc3000),
  // libm 0x8e000 (all pinned), libc 0x19c000 (libc audio 0x82000..0xfb000, pinned 20 KiB),
  // libasound 0x115000, ld-linux 0x28000.
  constexpr uintptr_t kOgBase = 0x10000000u;
  constexpr uintptr_t kLibmBase = 0x20000000u;
  constexpr uintptr_t kLibcBase = 0x30000000u;
  constexpr uintptr_t kAsoundBase = 0x40000000u;
  constexpr uintptr_t kLdBase = 0x50000000u;
  constexpr uintptr_t kHeapBase = 0x60000000u;
  constexpr uintptr_t kAudioDataBase = 0x70000000u;

  const std::vector<LockSpan> pinned = {
      {kOgBase + 0x34000u, kOgBase + 0xc3000u},      // .plt + .text.og_rt (572 KiB)
      {kLibmBase, kLibmBase + 0x8e000u},             // libm (568 KiB)
      {kLibcBase + 0x22000u, kLibcBase + 0x23000u},  // __errno_location (4 KiB)
      {kLibcBase + 0x9b000u, kLibcBase + 0x9e000u},  // memcpy/memmove/memset/memcmp (12 KiB)
      {kLibcBase + 0xbe000u, kLibcBase + 0xbf000u},  // clock_gettime (4 KiB)
  };

  auto runWith = [&](size_t audioDataKiB, size_t heapKiB) {
    std::vector<LockItem> items;
    if (audioDataKiB)
      items.push_back({kAudioDataBase, kAudioDataBase + audioDataKiB * 1024u, LockRank::kAudioData, "audio data"});
    if (heapKiB)
      items.push_back({kHeapBase, kHeapBase + heapKiB * 1024u, LockRank::kOtherHeap, "heap"});
    items.push_back({kOgBase, kOgBase + 0x61d000u, LockRank::kProgramCode, "og_zero"});
    items.push_back({kLibmBase, kLibmBase + 0x8e000u, LockRank::kOtherLibraries, "libraries"});
    items.push_back({kLibcBase + 0x82000u, kLibcBase + 0xfb000u, LockRank::kLibcAudio, "libc audio"});
    items.push_back({kLibcBase, kLibcBase + 0x19c000u, LockRank::kOtherLibraries, "libraries"});
    items.push_back({kAsoundBase, kAsoundBase + 0x115000u, LockRank::kLibasound, "libasound"});
    items.push_back({kLdBase, kLdBase + 0x28000u, LockRank::kOtherLibraries, "libraries"});
    return planMemoryLocks(std::move(items), pinned, kBudget, kPage);
  };

  // All four heap levels (0, 0.7 MiB, 1.2 MiB, 2.5 MiB): libasound and libc
  // audio stay completely locked and never overlap pinned pages.
  for (size_t heapKiB : {size_t{0}, size_t{716}, size_t{1228}, size_t{2560}}) {
    const PlannedLocks p = runWith(0, heapKiB);
    CHECK(lockSpanBytes(p.want) <= kBudget);
    CHECK_EQ(bytesFor(p.parts, "libasound"), 0x115000u);
    CHECK_EQ(bytesFor(p.over, "libasound"), 0u);
    CHECK(covers(p.want, kAsoundBase, kAsoundBase + 0x115000u));
    // libc audio is 484 KiB minus the 16 KiB already pinned inside it = 468 KiB.
    CHECK_EQ(bytesFor(p.parts, "libc audio"), 468u * 1024u);
    CHECK_EQ(bytesFor(p.over, "libc audio"), 0u);
    // Pinned pages are never included in `want`.
    CHECK(subtractLockSpans(pinned, p.want).size() == pinned.size());
    // Other heap is always locked before og_zero and remaining libraries.
    CHECK_EQ(bytesFor(p.parts, "heap"), heapKiB * 1024u);
    CHECK_EQ(bytesFor(p.over, "heap"), 0u);
  }

  // libc audio pages are counted once (deduplicated from "libraries").
  {
    const PlannedLocks p = runWith(0, 0);
    // Remaining libraries = libc (1648 - 20 pinned - 468 libc audio = 1160 KiB) + ld (160 KiB) = 1320 KiB.
    const size_t totalLibs = bytesFor(p.parts, "libraries") + bytesFor(p.over, "libraries");
    CHECK_EQ(totalLibs, 1320u * 1024u);
  }

  // Unpinned audio data ranks ahead of libasound and everything else.
  {
    const PlannedLocks p = runWith(6000, 1024);
    CHECK_EQ(bytesFor(p.parts, "audio data"), 6000u * 1024u);
    CHECK_EQ(bytesFor(p.over, "audio data"), 0u);
    CHECK_EQ(bytesFor(p.parts, "libasound"), 0x115000u);
    CHECK_EQ(bytesFor(p.parts, "libc audio"), 468u * 1024u);
    CHECK(bytesFor(p.over, "heap") > 0u);
    CHECK_EQ(bytesFor(p.parts, "og_zero"), 0u);
  }
}

TEST(ble_midi, status_carries_ble_conn) {
  MidiRouter router;
  MidiInput in(router);
  CHECK(!in.bleStatus().bleConn);
  BleStatus s;
  s.state = BleStatus::Waiting;
  s.bleConn = true;
  in.setBleStatus(s);
  CHECK(in.bleStatus().bleConn);
}

TEST(ble_midi, latency_locked_when_setup_missing_and_editable_when_ready) {
  Engine engine;
  ui::Synth synth(engine);
  ui::App app(testFonts(), &synth);
  ui::Input in;
  ui::Canvas canvas;
  double ms = 100.0;

  // Go to SET > MIDI > BLE (Shift+Tab -> SET, soft key 8 -> BLE, Enter -> body).
  tap(app, in, Key::Tab, ui::ModShift, ms);
  tap(app, in, Key::K8, 0, ms);
  tap(app, in, Key::Enter, 0, ms);

  // Case 1: Device without BLE setup (ble=0, bleConn=false, bleWarning=true once ON).
  ui::PlatformInfo pi;
  pi.ble = 0;
  pi.bleConn = false;
  pi.bleWarning = false;
  app.setPlatform(pi);
  // Turn BLE MIDI ON (row 0, Right = C).
  tap(app, in, Key::C, 0, ms);
  CHECK(synth.device().ble);
  pi.ble = 2;
  pi.bleWarning = true;
  pi.bleConn = false;
  app.setPlatform(pi);
  app.draw(canvas, ms, true);

  // Move to row 1 (BLE LATENCY) and try to change it: must stay false.
  tap(app, in, Key::X, 0, ms);
  tap(app, in, Key::C, 0, ms);
  CHECK(!synth.device().bleLowLatency);

  // Case 2: BlueZ OK (bleWarning=false) but origenesis-ble-conn stopped (bleConn=false): still blocked.
  pi.bleWarning = false;
  pi.bleConn = false;
  app.setPlatform(pi);
  app.draw(canvas, ms, true);
  tap(app, in, Key::C, 0, ms);
  CHECK(!synth.device().bleLowLatency);

  // Case 3: Full setup running (bleConn=true, bleWarning=false) + BLE ON: editable.
  pi.bleConn = true;
  pi.bleWarning = false;
  app.setPlatform(pi);
  app.draw(canvas, ms, true);
  tap(app, in, Key::C, 0, ms);
  CHECK(synth.device().bleLowLatency);
  tap(app, in, Key::Z, 0, ms);
  CHECK(!synth.device().bleLowLatency);

  // Case 4: BLE OFF with setup running: BLE LATENCY row must not be editable.
  tap(app, in, Key::F, 0, ms);  // up to row 0 (BLE MIDI)
  tap(app, in, Key::Z, 0, ms);  // BLE MIDI OFF
  CHECK(!synth.device().ble);
  pi.ble = 0;
  app.setPlatform(pi);
  tap(app, in, Key::X, 0, ms);  // down to row 1 (BLE LATENCY)
  tap(app, in, Key::C, 0, ms);  // Right: must stay false
  CHECK(!synth.device().bleLowLatency);
}

TEST(ble_midi, lang_files_have_no_local_paths_or_usb_gadget_ref) {
  const std::string dir = std::string(OG_SOURCE_DIR) + "/lang";
  for (const char* code : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    std::ifstream f(dir + "/" + code + ".json");
    REQUIRE(static_cast<bool>(f));
    std::string missingLine, noteLine;
    for (std::string line; std::getline(f, line);) {
      if (line.find("\"set.ble_setup_missing\"") != std::string::npos) missingLine = line;
      if (line.find("\"set.ble_note\"") != std::string::npos) noteLine = line;
    }
    REQUIRE(!missingLine.empty());
    REQUIRE(!noteLine.empty());
    CHECK(missingLine.find("origenesis-ble-setup") == std::string::npos);
    CHECK(missingLine.find("docs/device.md") == std::string::npos);
    CHECK(noteLine.find("USB") == std::string::npos);
  }
}
