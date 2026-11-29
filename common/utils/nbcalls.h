#pragma once
#include <string>

namespace zenkit { class DaedalusVm; }

// NB fix 241: the tracer of the calls of script functions, the twin of tools/pc-logger (nblog.dll on PC).
// With nblog.cfg (or nbcalls.cfg) in the folder of the game it writes nbcalls.txt: "[ms] NAME self=.. other=.." for the
// functions of the list, the same format as nblog.txt of the PC, to be compared by tools/nbcompare.py
struct NbCalls {
  static void hook(zenkit::DaedalusVm& vm);
  // NB fix 248: an event of the plugin (the PC logger writes "PLUGIN <what> self=<name>"): teleport_eligible, TELEPORT
  static void event(const char* what, const std::string& self);
  // NB fix 288: the recorder of the AI of the characters near the hero. nbcalls.cfg line "AI <radius in cm>" (only "AI" = 3000)
  // turns it on: the lines "[ms] AI <name> ..." go to nbcalls.txt; aiRadius() is 0 without it
  static float aiRadius();
  static void  aiWrite(const std::string& line);
  };
