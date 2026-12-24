// v0.99.29 (audit S1): files that survive a power cut, without making the
// screen wait for the disk.
//
// A file is written beside its place, brought to the disk (fsync), renamed
// over its place, and the folder is brought to the disk too, always in this
// order: whenever the power goes, the old file or the new one is there, whole.
//
// fsync takes from a few milliseconds to seconds on a slow card. Threads that
// may wait (HTTP, workers, tools, tests) wait for it. The UI thread never
// does: what it saves runs on the disk thread (ui: Synth::startSave()), the
// settings, saved as knobs turn, too (writeFileInBackground).
// App layer only: never call on the audio thread.
#pragma once

#include <functional>
#include <string>

namespace og {

// Puts `tmp`, written and closed, in the place of `path`: fsync, rename over
// it, fsync of the folder; back when all of it is done. On failure `path` is
// as it was and `tmp` is still there (the caller removes it or not).
bool commitFile(const std::string& tmp, const std::string& path, std::string* error = nullptr);

// writeFileAtomic() on the disk thread. A newer write of the same file
// replaces one that has not begun. Failures go to the log. `ownerOnly`: no
// other user can read the file.
void writeFileInBackground(const std::string& path, std::string data, bool ownerOnly = false);
// What a write not finished yet puts in `path` (false: none): who reads the
// file before that takes this.
bool pendingWrite(const std::string& path, std::string& data);
// `work` on the disk thread, after everything handed over before it. It must
// not wait for the disk thread itself, nor throw.
void runOnDiskThread(std::function<void()> work);
// Everything handed to the disk thread is on the disk (the program's end, a
// reset of the settings). Not on the disk thread; the UI thread only at the end.
void waitForDiskWrites();

// The turn to save: one save of the user's data at a time, whoever makes it (a
// screen, a browser). What would get in its way (loading, saving, deleting,
// renaming, RAND, UNDO) is refused until it ends. The turn is taken without
// waiting: false when another save has it. Forgets this thread's writeFault().
bool beginSave();
void endSave();
bool saveRunning();
// How long the save has been running (0: none), for "saving ...".
double saveRunningMs();
// For a thread that writes itself (HTTP): the turn until the end of the scope.
class SaveTurn {
 public:
  SaveTurn() : ok_(beginSave()) {}
  ~SaveTurn() {
    if (ok_) endSave();
  }
  SaveTurn(const SaveTurn&) = delete;
  SaveTurn& operator=(const SaveTurn&) = delete;
  explicit operator bool() const { return ok_; }

 private:
  bool ok_;
};

// Tests: called before every fsync, on the thread that does it, with the file
// or folder; false makes it fail (for the reason it leaves in errno). nullptr: none.
using DiskSyncHook = std::function<bool(const std::string& path, bool folder)>;
void setDiskSyncHook(DiskSyncHook hook);

}  // namespace og
