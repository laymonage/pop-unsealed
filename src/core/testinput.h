#pragma once
// Keys and mouse of a test run come from tools/pctest.py instead of the real devices (environment variable UNSEALED_TEST_INPUT).
void InstallTestInput();
bool GameHasFocus();                     // the game's window is in front; always true in such a run
void TestKey(int vk, bool down);         // presses a key of the test; nothing without one
void TestButton(int button, bool down);  // presses a mouse button of the test: 0 left, 1 right; nothing without one
bool KeyDown(int vk);                    // virtual key, from the real keyboard or from the test
