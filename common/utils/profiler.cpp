#include "profiler.h"

#include <Tempest/Log>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#if defined(_WIN32) && defined(_M_X64)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>

namespace {
constexpr int MaxDepth = 64;
constexpr int PathLen  = 10;

struct Frame {
  DWORD64 pc   = 0;
  DWORD64 func = 0;   // the start of the function (from the unwind table), the pc itself when there is none
  };

using Path = std::array<DWORD64,PathLen>;

struct PathHash {
  size_t operator()(const Path& p) const {
    size_t h = 1469598103934665603ull;
    for(auto v:p)
      h = (h ^ size_t(v)) * 1099511628211ull;
    return h;
    }
  };

HANDLE                                   target = nullptr;
std::thread                              sampler;
std::atomic_bool                         stopFlag{false};
std::atomic_bool                         isRunning{false};
uint64_t                                 startTick = 0;
uint64_t                                 samples   = 0;
uint64_t                                 failed    = 0;
std::unordered_map<DWORD64,uint64_t>     selfCount;
std::unordered_map<DWORD64,uint64_t>     pcCount;    // the exact address of the innermost frame
std::unordered_map<DWORD64,uint64_t>     totalCount;
std::unordered_map<Path,uint64_t,PathHash> paths;

// the scripts
const uint32_t*                          scriptPc   = nullptr;
std::vector<std::pair<uint32_t,std::string>> scriptFns;
DWORD64                                  execStart  = 0;   // zenkit::DaedalusVm::exec: the samples in the VM
uint64_t                                 scriptSamples = 0;
std::unordered_map<uint32_t,uint64_t>    scriptPcCount;

// the walk of the stack of the stopped thread: only reads of its stack and of the unwind tables, no allocation (the thread
// can hold the lock of the heap); a bad frame ends the walk (SEH, the stack of a driver may have no unwind info)
int walk(CONTEXT ctx, Frame* out) {
  int n = 0;
  __try {
    while(n<MaxDepth && ctx.Rip!=0) {
      DWORD64 imageBase = 0;
      auto*   fe        = RtlLookupFunctionEntry(ctx.Rip,&imageBase,nullptr);
      out[n].pc   = ctx.Rip;
      out[n].func = fe!=nullptr ? imageBase+fe->BeginAddress : ctx.Rip;
      ++n;
      if(fe==nullptr) {
        // a leaf function: the return address is on the top of the stack
        ctx.Rip  = *reinterpret_cast<DWORD64*>(ctx.Rsp);
        ctx.Rsp += 8;
        } else {
        PVOID   handlerData = nullptr;
        DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER,imageBase,ctx.Rip,fe,&ctx,&handlerData,&establisher,nullptr);
        }
      }
    }
  __except(EXCEPTION_EXECUTE_HANDLER) {
    }
  return n;
  }

void loop() {
  HANDLE timer = CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
  Frame  frames[MaxDepth];
  while(!stopFlag.load()) {
    if(timer!=nullptr) {
      LARGE_INTEGER due;
      due.QuadPart = -10000;   // 1 ms
      SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE);
      WaitForSingleObject(timer,INFINITE);
      } else {
      Sleep(1);
      }
    if(SuspendThread(target)==DWORD(-1)) {
      ++failed;
      continue;
      }
    CONTEXT ctx = {};
    ctx.ContextFlags = CONTEXT_FULL;
    int n = 0;
    if(GetThreadContext(target,&ctx))
      n = walk(ctx,frames);
    const uint32_t pc = scriptPc!=nullptr ? *scriptPc : 0;
    ResumeThread(target);
    if(n==0) {
      ++failed;
      continue;
      }
    // the thread goes on: from here on the maps may allocate
    ++samples;
    ++selfCount[frames[0].func];
    ++pcCount[frames[0].pc];
    for(int i=0; i<n; ++i) {
      bool seen = false;   // a recursive function is counted once per sample
      for(int r=0; r<i && !seen; ++r)
        seen = frames[r].func==frames[i].func;
      if(!seen)
        ++totalCount[frames[i].func];
      }
    Path p = {};
    for(int i=0; i<PathLen && i<n; ++i)
      p[size_t(i)] = frames[i].func;
    ++paths[p];
    if(execStart!=0 && scriptPc!=nullptr) {
      bool inVm = false;
      for(int i=0; i<n && !inVm; ++i)
        inVm = frames[i].func==execStart;
      if(inVm) {
        ++scriptSamples;
        ++scriptPcCount[pc];
        }
      }
    }
  if(timer!=nullptr)
    CloseHandle(timer);
  }

std::string symbolName(DWORD64 addr) {
  alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO)+512] = {};
  auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
  sym->SizeOfStruct = sizeof(SYMBOL_INFO);
  sym->MaxNameLen   = 511;
  DWORD64 disp = 0;
  if(SymFromAddr(GetCurrentProcess(),addr,&disp,sym))
    return std::string(sym->Name,sym->NameLen);
  IMAGEHLP_MODULE64 mod = {};
  mod.SizeOfStruct = sizeof(mod);
  char hex[32];
  if(SymGetModuleInfo64(GetCurrentProcess(),addr,&mod)) {
    std::snprintf(hex,sizeof(hex),"+0x%llx",static_cast<unsigned long long>(addr-mod.BaseOfImage));
    return std::string(mod.ModuleName)+hex;
    }
  std::snprintf(hex,sizeof(hex),"0x%llx",static_cast<unsigned long long>(addr));
  return hex;
  }
}

bool Profiler::start() {
  if(isRunning.load())
    return false;
  target = OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,GetCurrentThreadId());
  if(target==nullptr) {
    Tempest::Log::e("profile: the main thread cannot be opened (error ",int(GetLastError()),")");
    return false;
    }
  samples = 0;
  failed  = 0;
  scriptSamples = 0;
  scriptPcCount.clear();
  // the start of DaedalusVm::exec, by its name (the symbols are loaded once here, the samples only compare addresses)
  SymSetOptions(SYMOPT_UNDNAME|SYMOPT_DEFERRED_LOADS|SYMOPT_LOAD_LINES);
  if(!SymInitialize(GetCurrentProcess(),nullptr,TRUE))
    SymRefreshModuleList(GetCurrentProcess());
  {
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO)+256] = {};
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen   = 255;
    execStart = SymFromName(GetCurrentProcess(),"zenkit::DaedalusVm::exec",sym) ? sym->Address : 0;
    if(execStart==0)
      Tempest::Log::e("profile: zenkit::DaedalusVm::exec not found, no times of the scripts");
  }
  selfCount.clear();
  pcCount.clear();
  totalCount.clear();
  paths.clear();
  startTick = GetTickCount64();
  stopFlag  = false;
  isRunning = true;
  sampler   = std::thread(loop);
  Tempest::Log::i("profile: sampling the main thread");
  return true;
  }

bool Profiler::running() {
  return isRunning.load();
  }

void Profiler::setScript(const uint32_t* pc, std::vector<std::pair<uint32_t,std::string>> functions) {
  std::sort(functions.begin(),functions.end());
  scriptFns = std::move(functions);
  scriptPc  = pc;
  }

std::string Profiler::stop(const char* file) {
  if(!isRunning.load())
    return "profile: not running";
  stopFlag = true;
  sampler.join();
  isRunning = false;
  CloseHandle(target);
  target = nullptr;
  const uint64_t ms = GetTickCount64()-startTick;


  // the names: different addresses can be the same function (the pieces of a function that the compiler has split)
  std::unordered_map<DWORD64,std::string> names;
  auto nameOf = [&](DWORD64 a) -> const std::string& {
    auto it = names.find(a);
    if(it==names.end())
      it = names.emplace(a,symbolName(a)).first;
    return it->second;
    };
  auto byName = [&](const std::unordered_map<DWORD64,uint64_t>& m) {
    std::unordered_map<std::string,uint64_t> agg;
    for(auto& [a,c]:m)
      agg[nameOf(a)] += c;
    std::vector<std::pair<std::string,uint64_t>> v(agg.begin(),agg.end());
    std::sort(v.begin(),v.end(),[](auto& x, auto& y){ return x.second>y.second; });
    return v;
    };
  const auto self  = byName(selfCount);
  const auto total = byName(totalCount);
  std::vector<std::pair<Path,uint64_t>> pv(paths.begin(),paths.end());
  std::sort(pv.begin(),pv.end(),[](auto& x, auto& y){ return x.second>y.second; });

  const double n = double(std::max<uint64_t>(1,samples));
  std::string out;
  char line[1200];
  std::snprintf(line,sizeof(line),"profile of the main thread: %llu samples in %.1f s (%.0f per second), %llu not taken\n\n",
                static_cast<unsigned long long>(samples),double(ms)/1000.0,double(samples)*1000.0/double(std::max<uint64_t>(1,ms)),
                static_cast<unsigned long long>(failed));
  out += line;
  out += "== self (the time in the function itself) ==\n";
  for(size_t i=0; i<self.size() && i<60; ++i) {
    std::snprintf(line,sizeof(line),"%6.2f%%  %s\n",100.0*double(self[i].second)/n,self[i].first.c_str());
    out += line;
    }
  {
    // the hottest instructions, with the line of the source
    std::vector<std::pair<DWORD64,uint64_t>> hot(pcCount.begin(),pcCount.end());
    std::sort(hot.begin(),hot.end(),[](auto& x, auto& y){ return x.second>y.second; });
    out += "\n== the hottest addresses (the line of the source) ==\n";
    for(size_t i=0; i<hot.size() && i<40; ++i) {
      IMAGEHLP_LINE64 ln = {};
      ln.SizeOfStruct = sizeof(ln);
      DWORD disp = 0;
      std::string where;
      if(SymGetLineFromAddr64(GetCurrentProcess(),hot[i].first,&disp,&ln) && ln.FileName!=nullptr) {
        const char* f = ln.FileName;
        for(const char* q=ln.FileName; *q; ++q)
          if(*q=='\\' || *q=='/')
            f = q+1;
        where = std::string(f) + ":" + std::to_string(ln.LineNumber);
        }
      std::snprintf(line,sizeof(line),"%6.2f%%  %s  %s\n",100.0*double(hot[i].second)/n,symbolName(hot[i].first).c_str(),where.c_str());
      out += line;
      }
  }
  out += "\n== total (with what it calls) ==\n";
  for(size_t i=0; i<total.size() && i<120; ++i) {
    std::snprintf(line,sizeof(line),"%6.2f%%  %s\n",100.0*double(total[i].second)/n,total[i].first.c_str());
    out += line;
    }
  out += "\n== the most frequent stacks (the top 10 frames, the innermost first) ==\n";
  for(size_t i=0; i<pv.size() && i<25; ++i) {
    std::snprintf(line,sizeof(line),"%6.2f%%\n",100.0*double(pv[i].second)/n);
    out += line;
    for(auto a:pv[i].first) {
      if(a==0)
        break;
      out += "          ";
      out += nameOf(a);
      out += '\n';
      }
    }

  if(scriptSamples>0) {
    std::unordered_map<std::string,uint64_t> agg;
    for(auto& [pc,c]:scriptPcCount) {
      auto it = std::upper_bound(scriptFns.begin(),scriptFns.end(),pc,[](uint32_t a, const auto& f){ return a<f.first; });
      agg[it==scriptFns.begin() ? std::string("?") : std::prev(it)->second] += c;
      }
    std::vector<std::pair<std::string,uint64_t>> v(agg.begin(),agg.end());
    std::sort(v.begin(),v.end(),[](auto& x, auto& y){ return x.second>y.second; });
    std::snprintf(line,sizeof(line),"\n== the functions of the scripts (the samples in DaedalusVm::exec: %.1f%% of all; the share of all) ==\n",
                  100.0*double(scriptSamples)/n);
    out += line;
    for(size_t i=0; i<v.size() && i<80; ++i) {
      std::snprintf(line,sizeof(line),"%6.2f%%  %s\n",100.0*double(v[i].second)/n,v[i].first.c_str());
      out += line;
      }
    }

  std::ofstream f(file,std::ios::binary|std::ios::trunc);
  f.write(out.data(),std::streamsize(out.size()));

  std::string summary = "profile: " + std::to_string(samples) + " samples, written to " + file;
  if(!self.empty())
    summary += "; the most self time: " + self[0].first;
  Tempest::Log::i(summary);
  return summary;
  }

#else

bool Profiler::start() {
  Tempest::Log::e("profile: only on Windows x64");
  return false;
  }

std::string Profiler::stop(const char*) {
  return "profile: only on Windows x64";
  }

void Profiler::setScript(const uint32_t*, std::vector<std::pair<uint32_t,std::string>>) {
  }

bool Profiler::running() {
  return false;
  }

#endif
