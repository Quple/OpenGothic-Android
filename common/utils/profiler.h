#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

/// A sampling profiler of the main thread (Windows x64): another thread stops the main one about every millisecond, takes its
/// stack (the unwind tables of the module, no symbols at that time) and lets it go on. At the end the addresses get the names of
/// the functions (the .pdb next to the executable) and profile.txt next to log.txt says where the time went: "self" is the time
/// in the function itself, "total" the time with everything it called. For -autorun: `profile start`, `profile stop`.
namespace Profiler {
  /// the thread that calls it is the one that is sampled
  bool start();
  /// writes the report (profile.txt), returns a short summary for the log
  std::string stop(const char* file = "profile.txt");
  bool running();
  /// the scripts: the program counter of the VM (read in the samples that are inside zenkit::DaedalusVm::exec) and the
  /// functions of the scripts by their address, for the time of each function of Daedalus in the report
  void setScript(const uint32_t* pc, std::vector<std::pair<uint32_t,std::string>> functions);
}
