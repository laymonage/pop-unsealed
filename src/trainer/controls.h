#pragma once
// What the cheats that fly around (noclip.cpp, freecam.cpp) read from keyboard, mouse and controller.

struct Controls {
  float x, y, up;        // -1 to 1: right, forward, up
  float lookX, lookY;    // right stick, -1 to 1: right, up
  float mouseX, mouseY;  // how far the mouse moved in this frame, in the game's measure
  bool fast;
};
bool GamePaused();        // the pause menu is open, or another pause; the clock of the game runs on there
Controls ReadControls();  // all 0 while another window is in front

// The key that switches a cheat on and off, from unsealed.ini [Trainer].
class KeySwitch {
 public:
  bool Load(const char* setting);  // false: empty or unknown
  bool Pressed();                  // once per press

 private:
  int key_ = 0;
  bool down_ = false;
};
