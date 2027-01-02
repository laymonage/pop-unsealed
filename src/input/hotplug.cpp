// Controllers that are connected after the start. Our own fix, always on.
//
// The game looks for new controllers all the time (0x4FAE90) and lists them with its other input devices, but gives the devices their buttons only once,
// at the start (0x879260): for each device it goes through ten tables (0xE8FB20) and hands the ones for this kind of device to 0x840030, which writes them
// into one of two maps, button -> action, and adds the device to the map and to the players who use it. A later controller is in no map, so none of its
// buttons does anything, and the texts do not show them either. Here the same is done for every controller that is missing in a map. A map keeps its
// devices when they are unplugged, so a controller that comes back to its old place needs nothing.
//
// The page Controls > Xbox 360 Controller lists the controller's buttons, but the game fills it only when the menu is loaded, so for a later controller
// its column is empty. Here it is filled again whenever the page is opened.
#include "input/hotplug.h"
#include "input/buttons.h"
#include "input/controllerview.h"
#include "input/lastdevice.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cstddef>
#include <initializer_list>

namespace {

constexpr uint32_t kController = 2;  // kind of device

struct Table {
  uint32_t map;    // 0 or 1
  uint32_t codes;  // of the devices it is for: bits 0-3, 4-11, 12-15
};
struct Devices {  // input manager: [+4] = players, maps ..; [[+4]] = this
  uint8_t pad[0x14];
  void* groups[(0xBC - 0x14) / 4];
  uint16_t groupCount;
};
struct Map {  // what Input_FindMap returns
  uint32_t* devices;
  uint32_t count;  // & 0x3fff
};
static_assert(offsetof(Devices, groupCount) == 0xBC);

typedef void(__thiscall* InputFn)(uint8_t* manager);
typedef uint16_t(__thiscall* CountFn)(Devices*);
typedef uint32_t(__thiscall* IdFn)(Devices*, int index);
typedef uint32_t(__thiscall* CodeFn)(void* group, uint32_t device);
typedef Map*(__thiscall* FindMapFn)(void* input, uint32_t map);
typedef void(__thiscall* AssignFn)(void*, uint32_t device, uint32_t map, const Table*, uint8_t* manager);
typedef uint8_t(__thiscall* HasControllerFn)(uint8_t* manager);
InputFn g_input;
uint32_t g_tried[2][8];  // devices a map did not take: not again every frame
bool g_testLog;

uint32_t Code(Devices* d, uint32_t device, int slot) {
  uint32_t group = device >> 16;
  if (group >= d->groupCount) return 0;
  void* g = d->groups[group];
  return (*(CodeFn**)g)[slot](g, device);
}

bool Has(const Map* m, uint32_t device) {
  for (uint32_t i = 0; i < (m->count & 0x3fff); i++)
    if (m->devices[i] == device) return true;
  return false;
}

void Assign(uint8_t* manager, void* input, Devices* d, uint32_t device) {
  uint32_t codes = (Code(d, device, 4) & 0xf) | (Code(d, device, 5) & 0xff) << 4 | kController << 12;
  for (auto** t = (const Table**)Sym("g_ButtonTables"); *t; t++) {
    if (((*t)->codes & 0xffff) != codes || (*t)->map > 1) continue;
    uint32_t id = ((uint32_t*)((uint8_t*)input + 0xCC))[(*t)->map];
    Map* map = id == 0xffffffff ? nullptr : ((FindMapFn)Sym("Input_FindMap"))(input, id);
    if (!map || Has(map, device)) continue;
    uint32_t& tried = g_tried[(*t)->map][(device & 0xffff) % 8];
    if (tried == device) continue;
    ((AssignFn)Sym("Input_AssignDevice"))(nullptr, device, id, *t, manager);
    map = ((FindMapFn)Sym("Input_FindMap"))(input, id);
    bool ok = map && Has(map, device);
    if (!ok) tried = device;
    Log("controller %x: buttons of map %u %s", device, (*t)->map, ok ? "assigned" : "NOT assigned");
  }
}

// The state of the four slots as the game has it. For the log: with Steam Input it is Steam that decides which controller is in which slot.
struct Slot {  // group +4 + 0xE0 * slot
  uint8_t pad[0xA0];
  struct {
    uint32_t packet;
    uint16_t buttons;
    uint8_t triggers[2];
    int16_t sticks[4];
  } state[2];
  uint32_t pad2[5], current;  // index in state
  uint32_t idle;
  uint8_t connected, pad3[3];
};
static_assert(sizeof(Slot) == 0xE0 && offsetof(Slot, current) == 0xD4 && offsetof(Slot, connected) == 0xDC);

void LogSlots(void* group) {
  static bool was[4], used[4];
  auto* slots = (const Slot*)((uint8_t*)group + 4);
  for (int i = 0; i < 4; i++) {
    bool on = slots[i].connected != 0;
    if (on != was[i]) Log("controller slot %d: %s", i, on ? "connected" : "gone");
    if (on != was[i]) used[i] = false;
    was[i] = on;
    const auto& s = slots[i].state[slots[i].current & 1];
    if (on && !used[i] && (s.buttons || s.triggers[0] > 100 || s.triggers[1] > 100)) {
      used[i] = true;
      Log("controller slot %d: first button (%04x)", i, s.buttons);
    }
  }
}

// UNSEALED_TEST_ACTIONS=1: log the game's actions and whether it sees a controller
void LogActions(uint8_t* manager) {
  static uint32_t held;
  static int seen = -1;
  int now = ((HasControllerFn)Sym("Input_HasController"))(manager);
  if (now != seen) Log("test: the game %s a controller", (seen = now) ? "sees" : "does not see");
  int32_t player[5] = {};
  for (int a = 0; a < 18; a++) {
    bool on;
    if (a < 16) on = ((uint32_t(__thiscall*)(void*, int, int))Sym("Input_Held"))(player, a, 0) & 0xff;
    else {
      float v = ((float(__thiscall*)(void*, int, int))Sym("Input_Axis"))(player, a, 0);
      on = v > 0.5f || v < -0.5f;
    }
    if (on == !!(held & 1u << a)) continue;
    held ^= 1u << a;
    Log("test: action %d %s", a, on ? "on" : "off");
  }
}

void __fastcall InputHook(uint8_t* manager, void*) {
  g_input(manager);
  auto* input = manager ? *(uint8_t**)(manager + 4) : nullptr;
  auto* devices = input ? *(Devices**)input : nullptr;
  if (!devices) return;
  int n = ((CountFn)Sym("Devices_Count"))(devices);
  for (int i = 0; i < n; i++) {
    uint32_t device = ((IdFn)Sym("Devices_Id"))(devices, i);
    if (device && Code(devices, device, 6) == kController) Assign(manager, input, devices, device);
  }
  static int group = -1;  // the one whose update is 0x4FAE90
  for (int i = 0; group < 0 && i < devices->groupCount; i++)
    if ((*(uintptr_t**)devices->groups[i])[1] == Sym("Controllers_Update")) group = i;
  if (group >= 0) LogSlots(devices->groups[group]);
  UpdateLastDevice(devices->groups, devices->groupCount);
  UpdateButtonPrompts();
  if (g_testLog) LogActions(manager);
}

struct Array {
  uint8_t* data;
  uint32_t count;  // & 0x3fff
};
struct ControlsPage {  // the same class for the keyboard and the controller
  uint8_t pad[0x48];
  uint8_t keyboard, pad2[0x54 - 0x49];
  Array buttons;  // copied from the table in the exe
  Array* rows;    // one per action, 0x220 bytes, with the text of its buttons
};
static_assert(offsetof(ControlsPage, buttons) == 0x54 && offsetof(ControlsPage, rows) == 0x5C);
typedef void(__thiscall* PageOpenFn)(ControlsPage*, void*);
PageOpenFn g_pageOpen;

void __fastcall PageOpenHook(ControlsPage* page, void*, void* arg) {
  auto* manager = *(uint8_t**)Sym("g_InputDevicesPtr");
  if (!page->keyboard && page->rows && manager && ((HasControllerFn)Sym("Input_HasController"))(manager)) {
    page->buttons.count &= ~0x3fffu;
    ((void(__thiscall*)(void*, Array*))Sym("Input_AddController"))(nullptr, &page->buttons);
    for (uint32_t i = 0; i < (page->rows->count & 0x3fff); i++)
      ((void(__thiscall*)(void*, void* row, Array*))Sym("ControlsPage_RowText"))(page, page->rows->data + i * 0x220, &page->buttons);
    page->buttons.count &= ~0x3fffu;  // the game adds them again
  }
  g_pageOpen(page, arg);
  ShowControllerView(page);
}

}  // namespace

void InstallControllerHotplug() {
  g_testLog = GetEnvironmentVariableA("UNSEALED_TEST_ACTIONS", nullptr, 0) != 0;
  uintptr_t update = Sym("Input_UpdateCall");
  for (const char* s : {"Input_AssignDevice", "Input_FindMap", "Input_HasController", "Devices_Count", "Devices_Id", "Controllers_Update",
                        "g_ButtonTables"})
    if (!Sym(s)) update = 0;
  if (update) g_input = (InputFn)RedirectCall(update, (void*)&InputHook);
  // push ebp; mov ebp, esp; and esp, -8
  static const uint8_t kOpen[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};
  uintptr_t open = Sym("ControlsPage_Open");
  for (const char* s : {"ControlsPage_RowText", "Input_AddController", "Input_HasController", "g_InputDevicesPtr"})
    if (!Sym(s)) open = 0;
  if (open) g_pageOpen = (PageOpenFn)Detour(open, (void*)&PageOpenHook, sizeof kOpen, kOpen);
  if (!g_pageOpen) Log("controller hot-plug: hook of the controls page FAILED, its list can be empty");
  Log(g_input ? "controller hot-plug: ok" : "controller hot-plug: FAILED");
}
