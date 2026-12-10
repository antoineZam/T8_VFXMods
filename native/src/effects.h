#pragma once
#include <cstdint>
#include <string>

#include "settings.h"

// The spark itself: the Niagara effect attached to the fighter's socket, re-spawned on the rule's timing, and the
// sound when the first one appears. Calls into the game run on the game thread only (inside our hook).
namespace ms::effects {

// Watch thread, at the first match: the reflected functions and objects, the socket names, the Wwise export.
bool Init(std::string& report);
// Watch thread: (re)finds the colours' Niagara systems after a match starts or the ini changed, keeps them loaded;
// the ones not in memory are queued for GameTick.
void ResolveSystems();
// Game thread, once per frame: loads one queued effect (LoadAsset_Blocking), keeps it loaded.
void GameTick();
// Watch thread: true once after GameTick loaded an effect (ResolveSystems then finds its parameters' names).
bool TakeResolveRequest();

// Game thread: a spark was decided for `rule` when `side`'s move `move` started on `frame`.
void OnSpark(int side, int rule, uint32_t frame, uint32_t move);
// Game thread: `side` reached a new frame (after OnSpark on the frame the electric starts).
void OnFrame(int side, uint32_t frame, uint32_t move);
// Game thread: no more effects for `side`'s spark (a rollback turned it into no spark).
void Cancel(int side);
// Watch thread, at the end of a match.
void LogStats();

// What to do `d` frames after the electric started, with `spawned` effects so far: T8Mods' timing (delay, then
// every N frames for `duration` frames or until the move ends, at most `max`). Defaults: +1, +4, +7, +10, +13.
enum class Step { Wait, Spawn, Stop };
Step Schedule(const settings::Spark& sp, uint32_t d, int spawned);

}  // namespace ms::effects
