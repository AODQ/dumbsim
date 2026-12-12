# Core logic: decision code behind an interface

Status: done for the police. Police logic lives in `logic/police` and only
sees `logic/api/police.hpp`; the review at the end lists what is left.

## Why

Decision code (what a character or an organization chooses to do) can reach
the whole simulation today: the registry, every entity's components, the true
record of crimes, fields marked "only for debugging". Nothing stops it from
reading the truth, so shortcuts creep in and only show up when someone reads
the code.

The police code is a good example. It:

- matches a witness's sighting to who they are watching through
  `CrimeNotice::entity`, a debug field;
- has victims report a crime's kind and place by reading `crimes()`;
- looks people up in records by scanning every character's real name in the
  registry, which is fair as "the town's records" but was never decided as
  such;
- treats an officer's `believed` identity of a persona as the person's true
  `entt::entity`;
- keeps `debugCrime` on every case and reads `crimes()` in
  `police_case_judge`, to tally right and wrong verdicts.

The goal is that decision code can only use what is handed to it. When it
needs more, the change is a visible edit to the interface, for the user to
approve.

## The split

Two kinds of code, with a build-enforced boundary between them.

- **World** (`src/sim`, unchanged): what is true and what happens. Movement,
  doors, perception, whether a lock is picked, what got stolen, putting
  someone in a cell. It sees everything, as now.
- **Logic** (`logic/`, new): what someone decides. It sees only what the
  interface hands it.

Rendering, the app, debug panels, stats and tests keep seeing everything.

## Layout

```
logic/api/    the interface: headers, and small value types
logic/<x>/    decision code, namespace csim::logic
src/sim/      the world, plus the bridge that implements the interface
```

The interface sits outside `src/` on purpose. Everything under `src/` is
reachable from the `src` include root, so `#include <sim/...>` would still
work from `src/logic`. From `logic/` it can't even be found.

### What enforces it

1. **Include paths.** The static library `crime-sim-logic` is built from
   `logic/`. Its include path is `logic/` and srat, nothing else: `sim/`,
   `scenario/`, `city/` and entt can't be found. `crime-sim-core` links it
   and calls into it.
2. **API headers stand alone.** Nothing under `logic/api` includes anything
   from `src/`. `logic/api/api.cpp` includes every interface header with only
   that include path, so a header that leans on the simulation fails to
   build. Sim includes the API, never the other way round.
3. **`tools/boundary-check`**, run on every build: any file under `logic/`
   that includes `sim/`, `scenario/`, `city/`, `render/`, `app/`, `core/`,
   entt and the like, or a path with `..` or `src/`, fails the build with a
   pointer to propose an interface change instead.
4. **A rule in `CLAUDE.md`**: never change `logic/api/`, or the logic
   target's include paths and links, without the user's approval. Reviewing
   the boundary is reviewing those diffs.

## The interface

### Vocabulary types

Small value types that both sides speak move into `logic/api`. The old
`sim/` header becomes a one-line include of the new one, so sim code doesn't
change.

- `api/calendar.hpp`: `CalendarTimestamp`, `CalendarDuration` (already
  self-contained). Done.
- `api/character-name.hpp`: `CharacterName` and its text. Sampling stays in
  sim, since it needs `sampler.hpp`. Done.
- `api/character-traits.hpp`: `CharacterTraits` and the trait enums, without
  sampling. Done.
- `api/place.hpp`: `api::Place`, an opaque site id with a name and kind
  query. Logic never sees zones, regions or tiles. Where to go is said as a
  place, and the bridge works out the region (a house's doorstep, a store's
  floor, the station's desks).
- `api/memory-action.hpp`: the `MemoryAction` enums, split out of
  `memory-event.hpp`. Done.

`CommunicationContent` does not move for the pilot. It pulls in half the
sim. The police get their own message types instead, and the bridge converts.

### No true identities

Logic never holds an `entt::entity`. Knowing an entity is knowing who someone
really is, which is the deepest shortcut there is. Instead:

- **`api::Seen`**: someone in view right now, valid for this tick only, with
  the traits made out and how they come across (calm, fleeing, ...).
- **`api::IdNumber`**: the number on someone's id. Stable for that person, so
  two checks of the same person agree, but only obtainable legitimately: an
  id check someone agrees to, an arrest, caller id on the tip line, or a
  records lookup. The bridge keeps the private map from number to entity.

The police person table keeps `IdNumber` where it keeps `entity` today. Two
descriptions turning out to be one person stays a merge on the police's
side, exactly as now.

### Contexts: forwarding with checks

Logic is handed a context object for whoever is deciding. Its methods are
the whole interface. Each forwards to sim, and checks that the call is
possible for that someone, right now:

```cpp
// an officer, out working
struct api::OfficerContext {
	auto now() const -> CalendarTimestamp;
	auto here() const -> std::optional<Place>;
	auto onShift() const -> bool;
	auto seen() const -> srat::slice<Seen const>;
	// people who come to the door, woken if asleep
	auto knock(Place const home) -> std::vector<Seen>;
	// fails unless the person is close enough and awake
	auto askId(Seen const & who) -> IdAnswer;
	auto askWhatSeen(Seen const & who, Place const scene,
		CalendarTimestamp const at) -> SightingAnswer;
	auto askWhereabouts(Seen const & who, std::optional<IdNumber> about,
		CalendarTimestamp const at) -> WhereaboutsAnswer;
	// people this officer knows by name and face, from its own memory
	auto acquaintances(CharacterTraits const & looks) const
		-> std::vector<Acquaintance>;
	// -- requests, carried out by the world after the call
	auto goTo(Place const place) -> void;
	auto arrest(Seen const & who, u32 const caseId) -> void;
	auto radio(std::string text) -> void;
};

// the station itself
struct api::StationContext {
	auto now() const -> CalendarTimestamp;
	auto tipLine() -> std::vector<TipReport>;   // new since last tick
	auto officers() const -> srat::slice<OfficerStatus const>;
	// the town's records
	auto residents(Place const home) const -> std::vector<Record>;
	auto staff(Place const workplace) const -> std::vector<Record>;
	auto recordsByName(CharacterName const name) const
		-> std::optional<Record>;
	auto releaseCase(u32 const caseId) -> void;  // let anyone held go
};
```

Two kinds of call:

- **Questions and interviews run straight away.** Asking a question is an
  interaction with another character. The bridge checks it's allowed
  (in range, awake, not in the cell), runs the *other* character's side (the
  existing `character_crime_answer` and `character_question_answer`, which
  belong to the world from the police's point of view), and returns the
  answer.
- **Things that change the world are requests.** Moving, arresting and
  radioing are queued and carried out by the bridge after logic returns,
  under the world's rules. The bridge can also refuse them, for example an
  arrest of someone no longer in view.

Every call can be logged, so a debug panel can show exactly what the police
asked for and were told. This replaces the "why does it know that?" digging.

### Records, as an explicit capability

`recordsByName`, `residents` and `staff` are the town's public records. Today
they're registry scans. In the interface they become deliberate,
reviewable capabilities. Whether the police should have them at all is now a
decision you make on the API, not something an agent slipped in.

## The pilot: police

### Moves to `logic/police`

Everything the police decide:

- the case files: people as the police know them, statements, the board,
  leads, suspects and scoring, merges;
- taking tip line reports in and matching them to cases;
- dispatch: handing cases to pairs, calls first, putting cases aside;
- each officer's work: canvass, visits, interviews, arrests, desk work;
- deciding when a case goes to the judge or goes cold.

It runs as today, one serial system, with the bridge building the contexts
each tick.

### Stays in `src/sim`

- The station, tip line and radio channels, and hiring officers (scenario and
  city code).
- **Custody**: putting someone in the cell, keeping them asleep, letting them
  out. Logic asks; the world does it.
- **Citizens calling the police.** That's citizens' decisions, so it belongs
  in logic eventually, but it reads `CrimeNotice::entity` and `crimes()` and
  its fix depends on moving witness memory too. It's the obvious next system,
  out of scope for the pilot.
- **The truth, for debugging**: a sim-side table from case id to the crime it
  is really about, and the right and wrong verdict tally, kept by sim when the
  judge decides. Logic never sees it. The panels and stats read it.

### Verdicts

The player judges through the app, which calls
`logic::police_case_judge`. That returns who to hold and for how long. The
app hands that to sim custody, and sim records the truth tally against its
debug table.

## Steps

Each step is a commit that builds and passes the tests.

1. **Scaffolding.** `logic/api`, the `crime-sim-logic` target, the boundary
   check and the `CLAUDE.md` rule. Done.
2. **Vocabulary.** Move calendar, names, traits and the `MemoryAction` enum
   into `logic/api`, with `sim/` headers including them. Done. `Place` comes
   with the police interface, as it needs the bridge.
3. **Identities and the truth table.** Add `IdNumber` and its private map in
   sim. Move `debugCrime` and the verdict tally into the sim debug table.
   Panels and stats read from there.
4. **Case files into logic.** Move `police.hpp/.cpp` to `logic/police`,
   with `IdNumber` in place of `entity`. App, stats and tests point at the new
   headers.
5. **Officers and dispatch into logic.** The contexts and bridge, then the
   officer and desk work rewritten against them. `character-police.cpp`
   shrinks to the bridge, custody and citizens' reports.
6. **Review.** A short list of every API call the police ended up needing,
   and any shortcuts left on the sim side.

The police tests keep passing throughout, as the check that behaviour didn't
change.

## Open questions

1. **Names.** Settled: `logic/api`, `logic/<x>`, `csim::logic`.
2. **Immediate calls versus requests only.** I propose questions answer
   straight away and world changes are queued. The stricter alternative
   queues everything and delivers answers next tick. That's purer, but makes
   every interview a two-tick dance.
3. **Records.** Should the police get name lookup, residents and staff at
   all, or only what officers hear and see?
4. **Officers' own memory.** `acquaintances()` matches a description against
   people the officer knows by name and face. That's the officer's own
   memory, so it's fair. But character memory is a world-side system, and this
   is the one place the pilot's logic reads it. Fine for the pilot, or keep it
   out until memory itself has an interface?

## Review, after moving the police

What police logic uses, all of it in `logic/api/police.hpp`:

- **Station:** the time, place names and kinds, the tip line, the officer
  roster, residents, staff and name lookups in the town's records. Requests:
  file a call into a case, sentence, release.
- **Officer:** id, time, shift, where it is, whether it's at the station, who
  it can see, acquaintances by looks. Talking: knock, ask for id, ask what was
  seen, ask where someone was. Requests: go somewhere, go to the station,
  arrest, radio.

One change from the approved sketch: `arrest` returns the arrested person's
record, as anyone arrested has to show their id. Without it the police could
never charge someone they caught running.

Shortcuts left, all on the world's side of the line, for later:

- **Citizens calling the police** (`characters_police_report` in sim) still
  read `CrimeNotice::entity` to tell who a witness was watching, and
  `crimes()` for a crime's kind and place. The fix is moving witness and
  victim decisions into logic, which needs an interface to memory.
- **`recordsByName`** returns the first person with the name. Two people
  sharing a name will be mixed up, which is fair for records, but is a choice.
- **`seen()`** includes anyone inside the place the officer looks into, even
  when out of sight, standing in for looking around a room.
- **`knock()`** brings anyone home to the door, woken if asleep, without
  changing their sleep.
- **`acquaintances()`** reads the officer's own memory of names and faces.
