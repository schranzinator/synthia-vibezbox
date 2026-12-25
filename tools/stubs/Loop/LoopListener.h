#pragma once
#include <Arduino.h>
class LoopListener { public: virtual ~LoopListener(){} virtual void loop(uint micros) = 0; };
