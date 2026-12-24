// v0.98.8 (SPEC 8, 16): the material of the data folder (the SMP tab's
// FILES): the WAV files of Samples/, Tapes/ and Tables/, which patches use
// them, and renaming / deleting them. App layer, off the audio thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace og {

enum class MaterialFolder : uint8_t { Samples = 0, Tapes = 1, Tables = 2 };
inline constexpr int kMaterialFolders = 3;
// v0.98.8.5.1 (review #3): the most of a material file FILES and the picker
// hold for SPACE (what EDIT opens: 60 s mono / 30 s stereo, 11.5 MB); of a
// longer file the start is held and the waveform read a little at a time.
inline constexpr size_t kMaterialHoldFloats = 60 * 48000;
const char* materialFolderName(MaterialFolder f);  // "Samples", "Tapes", "Tables"

struct MaterialFile {
  // v0.98.8.5.1: a file in a folder under Tapes/ ("MK2 Flute"; the name is
  // "MK2 Flute/MK2Flute-C4.wav"); "" for the files of the folder itself.
  std::string folder;
  std::string rel;    // "Samples/REC_001.wav" (as patches refer to it)
  std::string name;   // "REC_001.wav"
  int64_t frames = 0;
  int sampleRate = 0;
  int channels = 0;
  int bits = 0;
  uint64_t bytes = 0;
  long long mtime = 0;  // seconds
  bool readable = false;
  bool tooLong = false;  // v0.99.8: rel too long for a patch (kWaveSourceMax): listed, not chosen
  double seconds() const { return sampleRate > 0 ? static_cast<double>(frames) / sampleRate : 0.0; }
};

// v0.98.11.2: what one listMaterial() call did.
struct MaterialListStats {
  int files = 0;
  int headersRead = 0;     // files whose WAV header was read (new or changed)
  bool indexRead = false;  // the index file (of this version) was read by this call
};

// v0.99.8: one folder of a material folder ("Samples/Drums/Kick": `sub`
// "Drums/Kick", "" for the top): the folders directly inside it and its
// *.wav files (not hidden ones), by name. Only this folder is read, never the
// folders below. A file's WAV header is read only when its size or time
// differ from what the folder's index remembers (v0.98.11.2; kept in memory
// and in Cache/material/<hash>.tsv, rewritten when it changed). A link is
// followed only when its real place is inside the material folder; folders
// deeper than kMaterialMaxDepth are not listed. `ok` false: no such folder
// (or not one that may be opened). Safe from any thread (one listing at a
// time); slow on first sight of many files, so the UI calls it from a thread
// of its own.
struct MaterialDir {
  bool ok = false;
  std::string sub;
  std::vector<std::string> folders;
  std::vector<MaterialFile> files;
};
MaterialDir listMaterialDir(const std::string& dataDir, MaterialFolder folder, const std::string& sub, MaterialListStats* stats = nullptr);
// A folder name `sub` that may be opened: clean (material_path.h), at most
// kMaterialMaxDepth levels.
bool materialSubOk(const std::string& sub);
// The folder of a material file inside its material folder:
// "Samples/Drums/Kick/k.wav" -> "Drums/Kick" (and Samples), "Samples/k.wav" -> "".
std::string materialSubOf(const std::string& rel, MaterialFolder* folder = nullptr);
// The files of the top of `folder` (and for Tapes/ those of the folders one
// level down, named "folder/x.wav", v0.98.8.5.1), by materialOrder.
std::vector<MaterialFile> listMaterial(const std::string& dataDir, MaterialFolder folder, MaterialListStats* stats = nullptr);
// "<dataDir>/Cache/material/<hash of dirRel>.tsv" (dirRel "Samples/Drums").
std::string materialIndexPath(const std::string& dataDir, const std::string& dirRel);
// Forgets the index held in memory (tests: the next call reads the file again).
void forgetMaterialIndex();

// Which patches use which file: the patches of `patchDir` (every source of
// their samples, tables, waves and images, SPEC 16).
struct MaterialUse {
  std::map<std::string, std::vector<std::string>> users;  // rel -> patch names
  std::map<std::string, std::vector<std::string>> files;  // rel -> patch files (user patches only)
  std::set<std::string> factory;                          // rel used by a factory patch
  // v0.98.8.5.1 (Gemini's review #8): rel -> the saved tape sets that name it
  // ("Tapes/x.json"; their users entry is "TAPESET <name>").
  std::map<std::string, std::vector<std::string>> sets;
  int patches = 0;
};
// v0.98.8.5.1: FILES' order of folders (the folder's own files, then each
// folder under Tapes/ together), then names.
bool materialOrder(const MaterialFile& a, const MaterialFile& b);

// v0.98.8.5.1 (Gemini's review #12): the file in rel's folder whose name is
// rel's, letters' case aside ("Samples/rec_001.wav" for "Samples/REC_001.wav"),
// other than `except`; "" when none. The device tells the two apart, Windows
// does not: a backup through a PC kept one of them.
std::string materialNameClash(const std::string& dataDir, const std::string& rel, const std::string& except = "");
// `dataDir` (v0.98.8.5.1, may be empty): the tape sets saved in its Tapes/ too.
MaterialUse scanMaterialUse(const std::string& patchDir, const std::string& dataDir = "");

// The file a source refers to ("Samples/x.wav?row=3" -> "Samples/x.wav",
// "imagesynth:Samples/x.png" -> "Samples/x.png"; "" for built-ins / image slots).
std::string sourceFile(const std::string& source);
// `source` with its file `from` replaced by `to` (the rest kept); false when
// it does not refer to `from`.
bool renameSource(std::string& source, const std::string& from, const std::string& to);

// A file name the device keyboard can type: ASCII letters, digits, '_' and '-', 1 .. 24.
bool validMaterialName(const std::string& stem);
// Unified UTF-8 file / stem / folder name rules (bytes, matching validPathSegment):
// used by Web upload, rename, move, and folder creation.
bool validFileName(const std::string& name);
bool validFileStem(const std::string& stem);
// "<prefix>_001" .. the first number above every "<prefix>_NNN" of the folder.
std::string nextMaterialName(const std::string& dataDir, MaterialFolder folder, const std::string& prefix);

// Renames `rel` to `newStem` (same folder, .wav kept) and rewrites the user
// patches that use it (`use.files`; factory patches never change). False
// with `error`; `rewritten` gets the patches changed.
bool renameMaterial(const std::string& dataDir, const std::string& rel, const std::string& newStem, const MaterialUse& use,
                    std::string& newRel, std::vector<std::string>* rewritten, std::string* error);
bool deleteMaterial(const std::string& dataDir, const std::string& rel, std::string* error);
// v0.99.8: moves `rel` into the folder `toSub` of its own material folder
// ("Drums/Kick", "" its top), the name kept, and rewrites the user patches
// and tape sets that use it, as renameMaterial(). Errors: "invalid path",
// "factory material", "invalid folder", "no such folder", "too long",
// "exists", or the file system's.
bool moveMaterial(const std::string& dataDir, const std::string& rel, const std::string& toSub, const MaterialUse& use,
                  std::string& newRel, std::vector<std::string>* rewritten, std::string* error);
// Renames `rel` to `newRel` (both checked by the caller) and rewrites the
// references (every one checked to fit first: "too long").
bool relinkMaterial(const std::string& dataDir, const std::string& rel, const std::string& newRel, const MaterialUse& use,
                    std::vector<std::string>* rewritten, std::string* error);

// A folder name (unified with validFileName / validFileStem via validPathSegment).
bool validFolderName(const std::string& name);
// Makes the folder `name` in `sub` of `folder` ("Samples/Drums" + "Kick").
// Errors: "invalid name", "invalid folder", "too deep", "no such folder",
// "exists" (in any letters' case), "too long" (a file in it could not be
// named), or the file system's.
bool makeMaterialFolder(const std::string& dataDir, MaterialFolder folder, const std::string& sub, const std::string& name,
                        std::string* newSub, std::string* error);
// Removes the folder `sub` (not the top) when it holds nothing but hidden
// files (".DS_Store", removed with it). Errors: "invalid folder", "no such
// folder", "not empty", or the file system's.
bool removeMaterialFolder(const std::string& dataDir, MaterialFolder folder, const std::string& sub, std::string* error);

// v0.99.9: then the files of the same name with another audio extension
// (".wav" / ".aif" / ".aiff"; not in Tables).
// v0.99.8: the files named `name` (letters' case aside) in the material folder `top` and its
// folders (kMaterialMaxDepth deep; links to folders not followed), for a
// missing material. Only folder entries are read (no WAV header). Stops
// after `maxEntries` entries or `maxMs`, or when `stop` is set: `partial`.
struct MaterialFound {
  std::vector<std::string> rels;  // "Samples/Drums/kick.wav", by path
  bool partial = false;
  int entries = 0;
  double ms = 0.0;
};
MaterialFound findMaterialByName(const std::string& dataDir, const std::string& top, const std::string& name,
                                 const std::atomic<bool>* stop = nullptr, int maxEntries = 50000, double maxMs = 10000.0);
// The material folder a source's file is in (Samples for anything else);
// materialTopOf: its first folder when a material folder (Images too), else "Samples".
MaterialFolder materialFolderOf(const std::string& rel);
std::string materialTopOf(const std::string& rel);

// Free space of the folder's file system (bytes; 0 when unknown).
uint64_t freeSpace(const std::string& dir);

}  // namespace og
