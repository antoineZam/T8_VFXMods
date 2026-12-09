#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Which fighter actor (BP_Character_XXX_C) plays which side. The player structs of the battle root are TEKKEN data,
// not Unreal objects: the link to the actor is found at each match, by two independent methods.
namespace ms::fighters {

struct Actor {
    uintptr_t obj = 0;
    std::string name, cls;
};

// The live fighter actors (class BP_Character_*_C; not components, not class defaults).
std::vector<Actor> FindActors();

// New match: forgets the sides, remembers the actors present. Any thread.
void Reset(const std::vector<Actor>& present);
// Side -> actor, once known (thread-safe).
bool SideActor(int side, Actor& out);
bool Resolved();
// The classes of the actors present (to match a rule while the sides are not known yet).
std::vector<std::string> PresentClasses();

// Method 1 (watch thread): the Unreal objects each player struct points to, followed up their Outer chain to a
// fighter actor. Logs what it finds.
void MapByPlayerRefs(const uintptr_t players[2]);
// Method 2 (game thread): the actor receiving OnPlayerMotionShift right after a side's move changed gets a vote.
void NoteMoveChange(int side, uint32_t frame);
void NoteMotionShift(uintptr_t actor, const uint32_t sideFrames[2]);
void LogVotes();

// Diagnostics (watch thread): objects the battle root points to; fighter-class properties that differ between
// the actors present.
void LogRootRefs(uintptr_t root);
void LogActorProperties(const std::vector<Actor>& actors);

}  // namespace ms::fighters
