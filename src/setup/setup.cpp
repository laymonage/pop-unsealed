// Setup.exe of the release: a window around tools\setup.py, which does the work (see there). It runs "python\python.exe tools\setup.py
// ..." from its own folder without a window, shows the lines it prints and moves the progress bar at "@ percent text".
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <string>
#include <thread>
#include <vector>

enum { kGame = 100, kGameBrowse, kFiles, kFilesBrowse, kFound, kInstall, kUninstall, kOverlay, kBar, kStatus };
enum { kLine = WM_APP, kEnd, kScanned };  // from the worker: lParam = std::wstring*; kEnd: wParam = exit code

static HWND g_wnd, g_game, g_files, g_found, g_bar, g_status;
static HANDLE g_job;  // ends the converter's processes together with this one
static std::wstring g_dir, g_error, g_notes;
static bool g_busy;
static int g_dpi = 96;

static int Scale(int v) { return MulDiv(v, g_dpi, 96); }

static std::wstring Text(HWND h) {
  std::wstring s(GetWindowTextLengthW(h) + 1, 0);
  s.resize(GetWindowTextW(h, s.data(), (int)s.size()));
  return s;
}

static std::wstring Wide(const std::string& s) {
  std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
  return w;
}

// Quoted for the command line; a backslash before the closing quote has to be doubled.
static std::wstring Quote(const std::wstring& s) {
  std::wstring q = L"\"" + s;
  for (size_t i = s.size(); i && s[i - 1] == L'\\'; --i) q += L'\\';
  return q + L"\"";
}

// Runs setup.py and hands over each line. Returns the exit code, or -1 when it does not start.
template <class F>
static int Run(const std::wstring& args, F&& line) {
  SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
  HANDLE rd, wr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si = {sizeof si};
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = si.hStdError = wr;
  PROCESS_INFORMATION pi;
  std::wstring exe = g_dir + L"python\\python.exe";
  std::wstring cmd = Quote(exe) + L" " + Quote(g_dir + L"tools\\setup.py") + L" " + args;
  BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, g_dir.c_str(),
                           &si, &pi);
  CloseHandle(wr);
  if (!ok) {
    CloseHandle(rd);
    return -1;
  }
  AssignProcessToJobObject(g_job, pi.hProcess);
  ResumeThread(pi.hThread);
  std::string buf;
  char part[4096];
  for (DWORD n; ReadFile(rd, part, sizeof part, &n, nullptr) && n;) {
    buf.append(part, n);
    for (size_t e; (e = buf.find('\n')) != std::string::npos; buf.erase(0, e + 1)) {
      std::string l = buf.substr(0, e);
      while (!l.empty() && l.back() == '\r') l.pop_back();
      line(Wide(l));
    }
  }
  DWORD code = 1;
  WaitForSingleObject(pi.hProcess, INFINITE);
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  CloseHandle(rd);
  return (int)code;
}

static bool PickFolder(HWND edit) {
  IFileOpenDialog* d;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return false;
  bool ok = false;
  d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
  IShellItem* item;
  wchar_t* path;
  if (SUCCEEDED(d->Show(g_wnd)) && SUCCEEDED(d->GetResult(&item))) {
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
      SetWindowTextW(edit, path);
      ok = true;
      CoTaskMemFree(path);
    }
    item->Release();
  }
  d->Release();
  return ok;
}

static void SetBusy(bool busy) {
  g_busy = busy;
  for (int id : {kGame, kGameBrowse, kFiles, kFilesBrowse, kInstall, kUninstall, kOverlay}) EnableWindow(GetDlgItem(g_wnd, id), !busy);
}

// Shows what is in the folder with the Xbox 360 files.
static void Scan() {
  SetWindowTextW(g_found, L"Searching...");
  SetBusy(true);
  std::thread([args = L"scan --files " + Quote(Text(g_files))] {
    bool epilogue = false;
    std::wstring notes;
    int code = Run(args, [&](const std::wstring& l) {
      if (l.rfind(L"epilogue\t", 0) == 0) epilogue = true;
      if (l.rfind(L"note: ", 0) == 0) notes += L" " + l.substr(6);
    });
    auto* s = new std::wstring(epilogue ? L"Found: the Epilogue." : L"The Epilogue is not in this folder.");
    *s += notes;
    if (code == -1) *s = L"Files of Setup are missing. Unpack the whole zip file first.";
    PostMessageW(g_wnd, kScanned, 0, (LPARAM)s);
  }).detach();
}

static bool GameChosen() {
  if (GetWindowTextLengthW(g_game)) return true;
  MessageBoxW(g_wnd, L"Choose the folder of Prince of Persia first.", L"pop-unsealed", MB_ICONINFORMATION);
  return false;
}

// Runs a command of setup.py that changes something; OnLine and OnEnd show how it goes.
static void Work(const std::wstring& args) {
  g_error.clear();
  g_notes.clear();
  SendMessageW(g_bar, PBM_SETPOS, 0, 0);
  SetWindowTextW(g_status, L"Starting...");
  SetBusy(true);
  std::thread([args] {
    int code = Run(args, [](std::wstring l) { PostMessageW(g_wnd, kLine, 0, (LPARAM) new std::wstring(std::move(l))); });
    PostMessageW(g_wnd, kEnd, code, 0);
  }).detach();
}

// May Steam's overlay run in the game? "blocked", "allowed", "ours" (allowed by Setup), or empty and the reason in error.
static std::wstring OverlayState(const std::wstring& game, std::wstring& error) {
  std::wstring state;
  int code = Run(L"overlay --game " + Quote(game), [&](const std::wstring& l) {
    if (l.rfind(L"overlay\t", 0) == 0) state = l.substr(8);
    if (l.rfind(L"error: ", 0) == 0) error = l.substr(7);
  });
  if (code == -1) error = L"Files of Setup are missing. Unpack the whole zip file first.";
  if (state.empty() && error.empty()) error = L"Something unexpected went wrong.";
  return state;
}

static void Overlay() {
  if (!GameChosen()) return;
  std::wstring game = Text(g_game), error, state = OverlayState(game, error);
  if (state.empty()) {
    MessageBoxW(g_wnd, error.c_str(), L"pop-unsealed", MB_ICONINFORMATION);
    return;
  }
  bool allow = state == L"blocked";
  const wchar_t* text =
      allow
          ? L"Steam disables its overlay for this game. Setting Overlay=1 in unsealed.ini allows the game to call the overlay on its "
            L"own.\n\n"
            L"It works with the keyboard, but it might not work with the Steam button on a Steam Controller or in Big Picture mode. Setup "
            L"can fix this by changing the game's entry in Steam's local data to let Steam run the overlay as normal.\n\n"
            L"This change can be undone by Steam when it updates its data or by you from here. You can reapply the fix afterwards.\n\n"
            L"Before applying, exit Steam first (Steam > Exit). Apply the fix now?"
          : L"The fix is applied: Steam runs its overlay for this game as normal. Keep Overlay=1 in unsealed.ini, else the controls stop "
            L"working after the overlay closes.\n\n"
            L"To undo the fix, exit Steam first (Steam > Exit). Undo the fix now?";
  if (MessageBoxW(g_wnd, text, L"pop-unsealed", MB_YESNO | MB_ICONQUESTION | (allow ? 0 : MB_DEFBUTTON2)) == IDYES)
    Work(L"overlay --game " + Quote(game) + (allow ? L" --set allow" : L" --set restore"));
}

static void Start(bool install, bool tweaks = false) {
  if (!GameChosen()) return;
  std::wstring game = Text(g_game), files = Text(g_files);
  if (!install && MessageBoxW(g_wnd, L"Remove the Epilogue from the game? Your saved games are kept.", L"pop-unsealed",
                              MB_YESNO | MB_ICONQUESTION) != IDYES)
    return;
  std::wstring args = (install ? L"install --game " : L"uninstall --game ") + Quote(game);
  if (install && !files.empty()) args += L" --files " + Quote(files);
  if (tweaks) args += L" --tweaks";
  std::wstring error;
  if (!install && OverlayState(game, error) == L"ours") {
    int answer = MessageBoxW(g_wnd,
                             L"Setup has allowed Steam's overlay for this game. Switch it off again, as Steam normally has it?\n\n"
                             L"Yes: exit Steam first (Steam > Exit). No: it stays allowed, but without the mod the controls stop working "
                             L"when the overlay closes.",
                             L"pop-unsealed", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (answer == IDCANCEL) return;
    if (answer == IDYES) args += L" --restore-overlay";
  }
  Work(args);
}

static void OnLine(const std::wstring& l) {
  if (l.rfind(L"@ ", 0) == 0) {
    size_t s = l.find(L' ', 2);
    SendMessageW(g_bar, PBM_SETPOS, _wtoi(l.c_str() + 2), 0);
    if (s != std::wstring::npos) SetWindowTextW(g_status, l.c_str() + s + 1);
  } else if (l.rfind(L"error: ", 0) == 0) {
    g_error = l.substr(7);
  } else if (!l.empty()) {
    g_notes += l + L"\n";
  }
}

static void OnEnd(int code) {
  SetBusy(false);
  if (code == 0) {
    SendMessageW(g_bar, PBM_SETPOS, 100, 0);
    SetWindowTextW(g_status, L"Done.");
    MessageBoxW(g_wnd, (g_notes + L"\nDone.").c_str(), L"pop-unsealed", MB_ICONINFORMATION);
    return;
  }
  SendMessageW(g_bar, PBM_SETPOS, 0, 0);
  SetWindowTextW(g_status, L"Nothing was changed.");
  if (code == 2) {
    g_error +=
        L"\n\nInstall only the tweaks for the main game (skip cutscenes and the launcher, window modes)? The Epilogue can be added later.";
    if (MessageBoxW(g_wnd, g_error.c_str(), L"pop-unsealed", MB_YESNO | MB_ICONQUESTION) == IDYES) Start(true, true);
    return;
  }
  if (g_error.empty())
    g_error =
        code == -1 ? L"Files of Setup are missing. Unpack the whole zip file first." : L"Something unexpected went wrong:\n" + g_notes;
  MessageBoxW(g_wnd, g_error.c_str(), L"pop-unsealed", MB_ICONERROR);
}

static HWND Add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
  static HFONT font;
  if (!font) {
    NONCLIENTMETRICSW m = {sizeof m};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, g_dpi);
    font = CreateFontIndirectW(&m.lfMessageFont);
  }
  DWORD ex = !lstrcmpW(cls, WC_EDITW) ? WS_EX_CLIENTEDGE : 0;
  HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, Scale(x), Scale(y), Scale(w), Scale(h), g_wnd, (HMENU)(INT_PTR)id,
                           nullptr, nullptr);
  SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
  return c;
}

static void Create() {
  const DWORD tab = WS_TABSTOP;
  Add(WC_STATICW, L"Folder of Prince of Persia (2008):", 0, 14, 12, 500, 18, -1);
  g_game = Add(WC_COMBOBOXW, L"", tab | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 14, 32, 400, 200, kGame);
  Add(WC_BUTTONW, L"Folder...", tab, 420, 31, 84, 26, kGameBrowse);
  Add(WC_STATICW, L"Folder with your Xbox 360 files (the Epilogue):", 0, 14, 70, 490, 18, -1);
  g_files = Add(WC_EDITW, (g_dir + L"assets").c_str(), tab | ES_AUTOHSCROLL, 14, 90, 400, 24, kFiles);
  Add(WC_BUTTONW, L"Folder...", tab, 420, 89, 84, 26, kFilesBrowse);
  g_found = Add(WC_STATICW, L"", 0, 14, 118, 490, 34, kFound);
  g_bar = Add(PROGRESS_CLASSW, L"", 0, 14, 158, 490, 18, kBar);
  g_status = Add(WC_STATICW, L"", SS_ENDELLIPSIS, 14, 182, 490, 18, kStatus);
  Add(WC_BUTTONW, L"Fix Steam overlay...", tab, 14, 212, 140, 30, kOverlay);
  Add(WC_BUTTONW, L"Install or repair", tab | BS_DEFPUSHBUTTON, 250, 212, 140, 30, kInstall);
  Add(WC_BUTTONW, L"Uninstall", tab, 400, 212, 104, 30, kUninstall);
  int code = Run(L"find", [](const std::wstring& l) {  // store TAB folder TAB "installed"
    size_t a = l.find(L'\t'), b = l.find(L'\t', a + 1);
    if (b != std::wstring::npos) SendMessageW(g_game, CB_ADDSTRING, 0, (LPARAM)l.substr(a + 1, b - a - 1).c_str());
  });
  SendMessageW(g_game, CB_SETCURSEL, 0, 0);
  if (code == -1) SetWindowTextW(g_status, L"Files of Setup are missing. Unpack the whole zip file first.");
}

static LRESULT CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case kGameBrowse: PickFolder(g_game); break;
        case kFilesBrowse:
          if (PickFolder(g_files)) Scan();
          break;
        case kInstall: Start(true); break;
        case kUninstall: Start(false); break;
        case kOverlay: Overlay(); break;
      }
      return 0;
    case kLine:
      OnLine(*(std::wstring*)lp);
      delete (std::wstring*)lp;
      return 0;
    case kEnd: OnEnd((int)wp); return 0;
    case kScanned:
      SetBusy(false);
      SetWindowTextW(g_found, ((std::wstring*)lp)->c_str());
      delete (std::wstring*)lp;
      return 0;
    case WM_CTLCOLORSTATIC: SetBkMode((HDC)wp, TRANSPARENT); return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CLOSE:
      if (g_busy && MessageBoxW(w, L"Setup is still working. Stop it?", L"pop-unsealed", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
      DestroyWindow(w);
      return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(w, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
  wchar_t path[MAX_PATH * 4];
  GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
  g_dir = path;
  g_dir.resize(g_dir.rfind(L'\\') + 1);
  (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  INITCOMMONCONTROLSEX cc = {sizeof cc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&cc);
  g_job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
  li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof li);
  g_dpi = GetDpiForSystem();
  WNDCLASSW wc = {};
  wc.lpfnWndProc = Proc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
  wc.lpszClassName = L"unsealed_setup";
  RegisterClassW(&wc);
  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  RECT r = {0, 0, Scale(518), Scale(256)};
  AdjustWindowRectExForDpi(&r, style, FALSE, 0, g_dpi);
  g_wnd = CreateWindowW(wc.lpszClassName, L"pop-unsealed Setup", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                        nullptr, nullptr, inst, nullptr);
  Create();
  ShowWindow(g_wnd, show);
  Scan();
  for (MSG m; GetMessageW(&m, nullptr, 0, 0);) {
    if (IsDialogMessageW(g_wnd, &m)) continue;
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
  return 0;
}
