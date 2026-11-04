# Changelog

How the numbers work: [Docs/VERSIONING.md](Docs/VERSIONING.md). In short: **MINOR** (0.**12**.0) = a release with
something new, **PATCH** (0.12.**3**) = fixes to it, at most 9 per minor. Everybody who plays together needs the same
version; the launcher updates itself.

Newest first.

## 0.12 — the AI companion blows up vehicles and climbs after you; checkpoints move the story on (2026-11-04)
- **0.12.0** The AI companion uses the LAW and C4 on enemy and objective vehicles (and asks you to step away first),
  follows you onto roofs, up ladders and over fences, takes the gun seat in the tank (Onslaught) and the VTOL
  (Ascension), fights back from cover and against the reinforcements on Awakening, and no longer gets stray vehicles
  of its own. Checkpoints now move the story on as in single player (Awakening's office objective, Strickland and
  what follows); old campaigns get the missed step at their saved checkpoint, or by hand with
  `coop_resend_savedone <checkpoint>`. After loads the tank's cannon fires and the companion gets back into your
  vehicle. The companion joins after Continue and comes back faster; lower-spec friends and the companion can join
  on Awakening and Core; moved players show at once, ladders and rolled barrels agree for everybody; a crash on a
  left-hand pickup fixed.

## 0.11 — the AI companion grows up, saves and loads, the campaign plays through (2026-10-08 … 2026-10-25)

0.11 ran to 47 releases before the numbering rules existed. Here they are by what they were about; every one but
0.11.34 was a full release (the launcher installed each).

### 0.11.43–0.11.47 — sound, carrying things, the story moves on (2026-10-22 … 2026-10-25)
- **0.11.47** Harbor after Rescue: no longer locked in place, or walking on air, when the companion or a friend joined
  during the intro (a save made so loads fine); every step of a scripted scene acts on the player it holds; the
  companion's bursts really fire.
- **0.11.46** You can move while a friend joins; the companion puts its rifle away in water and at a vehicle's gun;
  killed enemies move the story on (Rescue's graveyard and its VTOL, the alien waves); the companion is no longer
  killed by a fall out of nowhere or lost under the map.
- **0.11.45** The companion climbs banks and ledges with a run-up, and goes round after two failed tries.
- **0.11.44** Carrying things (crates, barrels) for everybody, the companion too; start/load crashes from a broken
  sound system fixed; a CryPak crash fixed; after the research dome's cutscene the companion comes to the host instead
  of pacing behind a wall; friends can join a host on Very High settings; vehicle gunners no longer fire at a cloaked
  friend.
- **0.11.43** The cause of the lost sound found (AI voice chat); "previous checkpoint" becomes the current one; the
  companion fights from the nearest cover and cloaks.

### 0.11.37–0.11.42 — vehicle guns and a smarter companion (2026-10-17 … 2026-10-21)
- **0.11.42** Vehicle guns turn for everyone; the companion against mounted guns; faster sound recovery.
- **0.11.41** A smarter companion (huts, doors, cover, peeking and leaning, the suit modes); a friend's cloak and
  lean reach the enemies.
- **0.11.40** The companion's vehicle gun no longer spins while the host steers.
- **0.11.39** The companion fires the car's gun in a continued campaign.
- **0.11.38** An endless gunfire sound is stopped.
- **0.11.37** The companion fires a vehicle's gun while the host drives; stalled joins recover.

### 0.11.23–0.11.36 — saves and loads (2026-10-12 … 2026-10-16)
- **0.11.36** No host crash after checkpoint loads; the companion stays in the game and visible; loads use the engine's
  own entity ids again (0.11.34's default off); the autotester.
- **0.11.35** A game that joins no longer pauses in the background.
- **0.11.34** A load gets the save's entity ids right by default (pushed, not released as a download; undone in
  0.11.36).
- **0.11.33** Soldiers armed after loads; sound no longer late; the companion joins after a hut collapses.
- **0.11.32** A vehicle gunner who sees an enemy and does not shoot is freed.
- **0.11.31** The AI goes on as saved after a load (no endless helicopter, no frozen convoy).
- **0.11.30** No crash on a load when a car seat holds an absent player.
- **0.11.29** The host's equipment after a load is checked against the checkpoint.
- **0.11.28** Weapons, accessories and the companion's car seat after a load.
- **0.11.27** The companion finds its way round fences and what blocks it.
- **0.11.26** Friends and the companion stay in the game through a load.
- **0.11.25** A checkpoint of the running level loads without a level load.
- **0.11.24** Mood music for every player; everybody down loads the last checkpoint.
- **0.11.23** Continue and quit crashes, a stuck story, sound, time of day, story characters.

### 0.11.16–0.11.22 — destruction, vehicles, the menu in Russian and English (2026-10-10)
- **0.11.22** The co-op menu no longer jumps between two sizes.
- **0.11.21** The console in the game's language.
- **0.11.20** The last English texts on the screen translated.
- **0.11.19** The co-op menu fits its texts; Russian and English.
- **0.11.18** Vehicles take damage; the level keeps its time of day.
- **0.11.17** Destruction is back (buildings break as in single player).
- **0.11.16** The vehicle camera follows after getting back in; the sound watch.

### 0.11.0–0.11.15 — the companion learns to fight (2026-10-08 … 2026-10-09)
- **0.11.15** No yellow balls instead of rocks and planks.
- **0.11.14** No grey screen and water sound in a vehicle.
- **0.11.13** The companion's grenades: two kills each.
- **0.11.12** Surer grenades, none thrown back at its own feet.
- **0.11.11** The companion spends its few grenades on groups.
- **0.11.10** The companion throws grenades; crash fixes.
- **0.11.9** The companion no longer throws grenades by picking up ammo boxes.
- **0.11.8** No player stuck with the left hand up at the head.
- **0.11.7** Campaign ammo capacities; no rifle stuck in one hand.
- **0.11.6** The companion no longer gets into a vehicle from afar.
- **0.11.5** The companion walks to vehicles and fires their guns; damage by distance and silencer.
- **0.11.4** R reloads again; checkpoints saved in a fight load.
- **0.11.3** No crash loading a checkpoint saved in a fight; the left hand comes back.
- **0.11.2** The companion no longer runs into walls or shoots at them.
- **0.11.1** The companion fights from cover, steers round walls, stops dithering.
- **0.11.0** A smarter companion, a third-person view while down, the pick-up animation.

## 0.10 — the AI companion (2026-10-07 … 2026-10-08)
- **0.10.4** Says clearly when the companion cannot join.
- **0.10.3** The companion joins reliably, revives and keeps shooting; no checkpoint freeze.
- **0.10.2** The companion's game draws nothing (no window, less load).
- **0.10.1** Single-player weapon damage, health and the damage enemies do.
- **0.10.0** An AI companion as the second player (a bot, or an AI agent through MCP).

## 0.9 — back to the checkpoint without a load (2026-09-27)
- **0.9.0** Everybody down: back at the last checkpoint without a load; revive fixes; armed vehicles after Continue.

## 0.8 — revive (2026-09-27)
- **0.8.0** Downed players are revived by holding F; everybody down means the last checkpoint.

## 0.7 — automatic updates (2026-09-26 … 2026-09-27)
- **0.7.5** A version mismatch says who has to update.
- **0.7.4** The game no longer shows through the menu.
- **0.7.3** The same version string everywhere; a failed join says why in the co-op menu.
- **0.7.2** No freeze under Wine when a relay connection ends.
- **0.7.1** A wide-screen menu; four CPU cores for working sound.
- **0.7.0** The launcher updates the mod by itself.

## 0.6 — the launcher (2026-09-26)
- **0.6.1** An installer for Linux (Wine).
- **0.6.0** CrysisCoop.exe, the launcher.

## 0.5 — the co-op menu (2026-09-26)
- **0.5.2** A friend's wait for an idle host is limited.
- **0.5.1** The menu moved to Network > Co-op game.
- **0.5.0** The co-op menu.

## 0.4 — codes, rejoining, campaigns (2026-09-26)
- **0.4.0** Join with a code, rejoin, several campaigns, progress kept on the server.

## 0.3 — progress saving (2026-09-26)
- **0.3.0** The campaign is saved at its checkpoints; Continue goes on from the last one.

## 0.2 — the first release (2026-09-26)
- **0.2.0** The single-player campaign played in co-op over the internet.
