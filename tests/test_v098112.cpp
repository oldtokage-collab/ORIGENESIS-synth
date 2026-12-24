// v0.98.11.2: the material index (a WAV header read only for a file new or
// changed since it was listed; Cache/material_index.tsv between runs) and the
// material lists made on a thread of their own (SMP, the picker).
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "material.h"
#include "material_lists.h"
#include "test.h"
#include "wav.h"

using namespace og;

namespace {

namespace fs = std::filesystem;

fs::path freshRoot(const char* name) {
  const fs::path root = fs::temp_directory_path() / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Samples");
  fs::create_directories(root / "Tapes/Flute");
  fs::create_directories(root / "Tables");
  return root;
}

void wav(const fs::path& p, int frames) {
  const std::vector<float> mono(static_cast<size_t>(frames), 0.1f);
  REQUIRE(writeWavMono(p.string(), mono, 48000, WavFormat::Pcm16));
}

std::string readAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

}  // namespace

TEST(material_index, headers_read_once_then_from_the_index_file) {
  const fs::path root = freshRoot("og_v098112_index");
  wav(root / "Tapes/a_C4.wav", 4800);
  wav(root / "Tapes/Flute/f_C4.wav", 2400);
  wav(root / "Tapes/Flute/f_C5.wav", 1200);
  forgetMaterialIndex();

  MaterialListStats st;
  std::vector<MaterialFile> l = listMaterial(root.string(), MaterialFolder::Tapes, &st);
  REQUIRE(l.size() == 3u);
  CHECK_EQ(st.files, 3);
  CHECK_EQ(st.headersRead, 3);
  CHECK(!st.indexRead);  // none yet
  CHECK(fs::exists(materialIndexPath(root.string(), "Tapes")));
  CHECK_EQ(l[0].frames, 4800);
  CHECK(l[1].rel == "Tapes/Flute/f_C4.wav");
  CHECK_EQ(l[1].frames, 2400);

  // Again: nothing read (the index in memory).
  l = listMaterial(root.string(), MaterialFolder::Tapes, &st);
  CHECK_EQ(st.headersRead, 0);
  CHECK(!st.indexRead);
  CHECK_EQ(l[2].frames, 1200);
  CHECK_EQ(l[2].channels, 1);
  CHECK(l[2].readable);

  // A new run: the index file.
  forgetMaterialIndex();
  l = listMaterial(root.string(), MaterialFolder::Tapes, &st);
  CHECK(st.indexRead);
  CHECK_EQ(st.headersRead, 0);
  REQUIRE(l.size() == 3u);
  CHECK_EQ(l[1].frames, 2400);
  CHECK_EQ(l[1].sampleRate, 48000);
  CHECK_EQ(l[1].bits, 16);

  // Another folder of the same data folder keeps the Tapes entries.
  wav(root / "Samples/s.wav", 100);
  listMaterial(root.string(), MaterialFolder::Samples, &st);
  CHECK_EQ(st.headersRead, 1);
  l = listMaterial(root.string(), MaterialFolder::Tapes, &st);
  CHECK_EQ(st.headersRead, 0);
}

TEST(material_index, a_changed_file_is_read_again_and_a_gone_one_forgotten) {
  const fs::path root = freshRoot("og_v098112_change");
  wav(root / "Samples/a.wav", 4800);
  wav(root / "Samples/b.wav", 4800);
  forgetMaterialIndex();
  MaterialListStats st;
  listMaterial(root.string(), MaterialFolder::Samples, &st);
  CHECK_EQ(st.headersRead, 2);

  wav(root / "Samples/a.wav", 9600);  // another size
  fs::remove(root / "Samples/b.wav");
  std::vector<MaterialFile> l = listMaterial(root.string(), MaterialFolder::Samples, &st);
  CHECK_EQ(st.headersRead, 1);
  REQUIRE(l.size() == 1u);
  CHECK_EQ(l[0].frames, 9600);
  const std::string text = readAll(materialIndexPath(root.string(), "Samples"));
  CHECK(text.find("\na.wav\t") != std::string::npos);  // v0.99.8: one index per folder, by file name
  CHECK(text.find("b.wav") == std::string::npos);

  // Same size, another time: read again.
  const auto t = fs::last_write_time(root / "Samples/a.wav");
  fs::last_write_time(root / "Samples/a.wav", t + std::chrono::seconds(5));
  listMaterial(root.string(), MaterialFolder::Samples, &st);
  CHECK_EQ(st.headersRead, 1);

  // An index file of another version, or broken lines: ignored, read again.
  forgetMaterialIndex();
  {
    std::ofstream f(materialIndexPath(root.string(), "Samples"), std::ios::binary | std::ios::trunc);
    f << "ORIGENESIS material index 0\nSamples/a.wav\t1\t2\t1\t3\t4\t5\t6\n";
  }
  l = listMaterial(root.string(), MaterialFolder::Samples, &st);
  CHECK_EQ(st.headersRead, 1);
  CHECK_EQ(l[0].frames, 9600);
  forgetMaterialIndex();
  {
    std::ofstream f(materialIndexPath(root.string(), "Samples"), std::ios::binary | std::ios::trunc);
    f << "ORIGENESIS material index 2\ndir\tSamples\na.wav\tbroken\n\n\tx\n";
  }
  l = listMaterial(root.string(), MaterialFolder::Samples, &st);
  CHECK_EQ(st.headersRead, 1);
  CHECK_EQ(l[0].frames, 9600);
}

TEST(material_index, lists_on_a_thread_of_their_own) {
  const fs::path root = freshRoot("og_v098112_lists");
  wav(root / "Samples/a.wav", 480);
  wav(root / "Tapes/t_C4.wav", 480);
  wav(root / "Tapes/Flute/f_C4.wav", 480);
  forgetMaterialIndex();
  ui::MaterialLists::setInline(false);
  {
    ui::MaterialLists lists;
    CHECK(!lists.known(MaterialFolder::Tapes));
    lists.request(root.string());
    lists.request(root.string(), ui::MaterialLists::bit(MaterialFolder::Tapes));  // while one runs: follows it
    lists.wait();
    CHECK(!lists.busy());
    CHECK(lists.known(MaterialFolder::Samples));
    CHECK(lists.known(MaterialFolder::Tapes));
    CHECK(lists.known(MaterialFolder::Tables));
    // v0.99.8: one folder at a time: Tapes/ holds t_C4.wav and the folder Flute.
    CHECK_EQ(static_cast<int>(lists.list(MaterialFolder::Tapes).size()), 1);
    CHECK((lists.folders(MaterialFolder::Tapes) == std::vector<std::string>{"Flute"}));
    CHECK_EQ(static_cast<int>(lists.list(MaterialFolder::Tables).size()), 0);
    CHECK_EQ(lists.lastHeaders(), 0);  // the second listing: from the index

    // The screen's own changes at once.
    lists.rename("Tapes/t_C4.wav", "Tapes/z_C4.wav");
    CHECK(lists.list(MaterialFolder::Tapes)[0].rel == "Tapes/z_C4.wav");
    CHECK(lists.list(MaterialFolder::Tapes)[0].name == "z_C4.wav");
    lists.erase("Samples/a.wav");
    CHECK(lists.list(MaterialFolder::Samples).empty());
    // The next listing shows the folder as it is.
    lists.request(root.string());
    lists.wait();
    CHECK(lists.list(MaterialFolder::Samples).size() == 1u);
    CHECK(lists.list(MaterialFolder::Tapes)[0].rel == "Tapes/t_C4.wav");

    // Another data folder: nothing of the first is known.
    const fs::path other = freshRoot("og_v098112_lists2");
    lists.request(other.string(), ui::MaterialLists::bit(MaterialFolder::Samples));
    CHECK(!lists.known(MaterialFolder::Tapes));
    lists.wait();
    CHECK(lists.known(MaterialFolder::Samples));
    CHECK(lists.list(MaterialFolder::Samples).empty());
  }
  ui::MaterialLists::setInline(true);
}
