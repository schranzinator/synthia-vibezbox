#pragma once
#include <Arduino.h>
#include <map>
#include <vector>
struct MatrixPixel { uint8_t r, g, b, i; };
struct Matrix {
	int w, h; std::vector<MatrixPixel> px; int pushes = 0; std::vector<MatrixPixel> shown;
	Matrix(int w_, int h_) : w(w_), h(h_), px(w_ * h_, MatrixPixel{0,0,0,0}), shown(px) {}
	void clear(){ for(auto& p : px) p = MatrixPixel{0,0,0,0}; }
	void push(){ shown = px; pushes++; }
	void setBrightness(uint8_t){}
	void drawPixel(uint16_t x, uint16_t y, const MatrixPixel& c){ if(x < w && y < h) px[y * w + x] = c; }
	void drawPixel(uint16_t i, const MatrixPixel& c){ if(i < px.size()) px[i] = c; }
	int lit() const { int n = 0; for(auto& p : shown) n += p.i > 0; return n; }
};
struct Input {
	std::map<int, void(*)()> press, release;
	void setBtnPressCallback(uint8_t pin, void(*cb)()){ press[pin] = cb; }
	void setBtnReleaseCallback(uint8_t pin, void(*cb)()){ release[pin] = cb; }
};
struct Charlie { void setBrightness(uint8_t){} };
struct SynthiaImpl {
	Matrix TrackMatrix{16,5}, CursorMatrix{16,1}, SlidersMatrix{2,8}, TrackRGB{5,1}, SlotRGB{5,1};
	Input in; Charlie ch;
	Input* getInput(){ return &in; }
	Charlie& getCharlie(){ return ch; }
};
extern SynthiaImpl Synthia;
struct SliderInput { void(*l)(uint8_t) = nullptr; void(*r)(uint8_t) = nullptr;
	void setLeftPotCallback(void(*c)(uint8_t)){ l = c; } void setRightPotCallback(void(*c)(uint8_t)){ r = c; } };
struct EncoderInput { void(*l)(int8_t) = nullptr; void(*r)(int8_t) = nullptr;
	void setLeftEncCallback(void(*c)(int8_t)){ l = c; } void setRightEncCallback(void(*c)(int8_t)){ r = c; } };
extern SliderInput Sliders; extern EncoderInput Encoders;
struct SettingsData { uint8_t brightness = 150; };
struct SettingsImpl { SettingsData d; SettingsData& get(){ return d; } void store(){} };
extern SettingsImpl Settings;
#define BTN_1 0
#define BTN_2 1
#define BTN_3 2
#define BTN_4 3
#define BTN_5 4
#define BTN_ENC_L 5
#define BTN_ENC_R 6
