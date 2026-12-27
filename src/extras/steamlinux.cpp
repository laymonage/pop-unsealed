// Steam overlay under Proton (unsealed.ini [Steam] Overlay, see steam.cpp). There the overlay is a part of Steam for Linux: Steam puts its
// gameoverlayrenderer.so and a Vulkan layer into the game's process although it has the overlay switched off for the game, only the overlay's
// program, gameoverlayui, is not started. As on Windows we start it, with the arguments that Steam uses for other games.
//
// It needs the libraries and variables of Steam itself, which runs in a container of its own (Steam Deck, December 2026), and so does the game. From
// the game's container nobody gets into Steam's, so Valve's steam-runtime-launch-client asks a service beside Steam to run the second half of
// the script, which goes in from outside. The process ids are the same everywhere.
// Wine runs a Linux program like any other with CreateProcess, but only the command line and the folder arrive everywhere: Proton 11 leaves out variables
// that we set (Proton 10 does not), and both close the output of a program that a windowed one starts. So the script is an argument, and it opens its log itself.
// Not done in Game Mode: Steam has another overlay there. If anything is missing, nothing is started; overlay.log beside our log tells why.
#include "extras/steamlinux.h"
#include "core/log.h"
#include <windows.h>
#include <cstring>
#include <initializer_list>
#include <string>

namespace {

// In the game's container, in the folder of our logs. $1 = name of the game's exe, $2 = Steam's number of the game, $3 = the second script
const char kInside[] = R"sh(
exec >overlay.log 2>&1
unset LD_PRELOAD  # the renderer, for the game only
echo "desktop ${XDG_CURRENT_DESKTOP:-not known}"
if [ "${XDG_CURRENT_DESKTOP,,}" = gamescope ]; then echo "Game Mode, the overlay is left to Steam"; exit; fi
game=
for d in /proc/[0-9]*; do  # Wine names the process after the exe, Linux keeps 15 letters of it
  read -r name 2>/dev/null <$d/comm
  if [ "$name" = "${1:0:15}" ] && grep -qs 'gameoverlayrenderer\.so' $d/maps; then game=${d#/proc/}; fi
done
[ "$game" ] || { echo "Steam's overlay is not in the game"; exit 2; }
for client in steam-runtime-launch-client /usr/lib/pressure-vessel/from-host/bin/steam-runtime-launch-client; do
  command -v $client >/dev/null && break
  client=
done
[ "$client" ] || { echo "steam-runtime-launch-client is missing"; exit 3; }
echo "game $game, $client"
$client --alongside-steam -- /bin/bash -c "$3" bash $game "$2"
code=$?
if [ $code -ge 125 ]; then echo "no answer from the service beside Steam, exit code $code. Services:"; $client --list; fi
)sh";

// Beside Steam. $1 = process of the game, $2 = as above
const char kOutside[] = R"sh(
for d in /proc/[0-9]*; do
  if tr '\0' ' ' 2>/dev/null <$d/cmdline | grep -q "gameoverlayui .*-pid $1 "; then echo "the overlay runs already"; exit 0; fi
done
above() {  # the nearest process named steam above process $1
  p=$1
  while p=$(sed -n 's/^PPid:[[:space:]]*//p' /proc/$p/status 2>/dev/null) && [ "${p:-0}" -gt 1 ]; do
    if [ "$(cat /proc/$p/comm 2>/dev/null)" = steam ]; then echo $p; return; fi
  done
}
place() { readlink /proc/$1/ns/mnt; }
# On the Steam Deck there are two: an outer one, which the game belongs to, and in a container the client itself, which knows the overlay.
outer=$(above $1)
steam=$outer
for d in /proc/[0-9]*; do
  s=${d#/proc/}
  case $(cat $d/comm 2>/dev/null):$(readlink $d/exe) in steam:*/steam) ;; *) continue;; esac
  up=$(above $s)
  echo "steam process $s, above it ${up:-none}, $(place $s)"
  if [ "$outer" ]; then
    [ "$(place $s)" != "$(place $outer)" ] && [ "$(above $outer)" != $s ] || continue
  fi
  if [ -z "$up" ] || [ "$(place $up)" != "$(place $s)" ]; then  # else a child of the client
    steam=$s
    if [ "$up" = "$outer" ]; then break; fi
  fi
done
[ "$steam" ] || { echo "Steam's process was not found"; exit 4; }
dir=$(dirname "$(readlink /proc/$steam/exe)")
vars=()
while IFS= read -r -d '' v; do case $v in *=*) vars+=("$v");; esac; done </proc/$steam/environ
into=()
if [ "$(readlink /proc/$steam/ns/mnt)" != "$(readlink /proc/self/ns/mnt)" ]; then
  into=(nsenter -t $steam -U --preserve-credentials -m --)
fi
echo "steam $steam, $dir, ${#vars[@]} variables, container: ${into[*]:-no}"
"${into[@]}" env -i "${vars[@]}" /bin/sh -c 'cd "$1" && shift && exec ./gameoverlayui "$@"' sh "$dir" \
  -pid $1 -steampid $steam -manuallyclearframes 0 -gameid $2 </dev/null &
sleep 5
if kill -0 $! 2>/dev/null; then echo "overlay started"; exit 0; fi
wait $!
echo "the overlay ended at once, exit code $?"
exit 5
)sh";

// One argument of a command line, by the rules that Windows and Wine share: backslashes count only before a quote.
void AddArgument(std::string& cmd, const char* text) {
  cmd += cmd.empty() ? "\"" : " \"";
  size_t slashes = 0;
  for (; *text; text++) {
    if (*text == '"') cmd.append(slashes + 1, '\\');
    slashes = *text == '\\' ? slashes + 1 : 0;
    cmd += *text;
  }
  cmd.append(slashes, '\\');
  cmd += '"';
}

}  // namespace

bool OnWine() { return GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version") != nullptr; }

void StartOverlayOnLinux(const char* gameId) {
  char exe[MAX_PATH];
  GetModuleFileNameA(nullptr, exe, MAX_PATH);
  const char* name = strrchr(exe, '\\');
  std::string cmd;
  for (const char* arg : {"bash", "-c", kInside, "bash", name ? name + 1 : exe, gameId, kOutside}) AddArgument(cmd, arg);
  STARTUPINFOA si = {sizeof si};
  PROCESS_INFORMATION pi = {};
  BOOL ok = CreateProcessA("\\\\?\\unix\\bin\\bash", cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, LogDir(), &si, &pi);
  DWORD error = GetLastError();
  if (pi.hThread) CloseHandle(pi.hThread);
  if (pi.hProcess) CloseHandle(pi.hProcess);
  if (ok) Log("steam: starting the overlay of Steam for Linux, see overlay.log");
  else Log("steam: overlay of Steam for Linux NOT started, error %lu", error);
}
