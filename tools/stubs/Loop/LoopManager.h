#pragma once
#include "LoopListener.h"
#include <vector>
struct LoopManager { static std::vector<LoopListener*>& l(){ static std::vector<LoopListener*> v; return v; }
  static void addListener(LoopListener* x){ l().push_back(x); }
  static void loop(){ for(auto* x : l()) x->loop(0); } };
