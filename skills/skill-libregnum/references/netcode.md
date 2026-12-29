# Netcode (0.40, 0.44)

Full pages: `docs/guides/multiplayer.org`, `docs/modules/replay/rollback.org`, `docs/modules/replay/udp-transport.org`, `docs/modules/net/{lag-compensation,nat,relay,fan-out}.org`, `docs/guides/hosting-a-relay.org`. Runnable: `examples/netcode-demo.c`, `examples/lag-compensation-demo.c` (headless, exit 1 on failure), `examples/relay-demo.c` (`--self-test`).

## Choose

- 2 to 8 players, quick, small state, friends: `LrgRollbackSession` between the players.
- Strangers, shooters, anything ranked: a server that decides, `LrgLagCompensator` for shots.
- Hundreds in one world: the MMO module. Turns or chat: `LrgNetServer` / `LrgNetClient` (TCP).

## Rollback session

1. The game must be deterministic first (`docs/modules/replay/determinism.org`): logic in the `LrgSimulation` `tick` signal, every changed object registered.
2. `lrg_udp_transport_new()`, then `set_key (transport, my_slot, key)`, then `add_peer()` for everybody (over the internet: not `add_peer()` but `LrgNatTraversal`, below). Without a key `add_peer()` fails since 0.44; `set_insecure (transport, TRUE)` is for local tests. The key comes from `lrg_udp_transport_generate_key()` in the lobby, over TLS, one per match. Key before peers.
3. `lrg_rollback_session_new (sim, transport, my_slot)`; `set_player_vacant()` for empty slots, the same on every peer.
4. Each frame `lrg_rollback_session_advance_frame (session, input, &error)`. `FALSE` without an error: draw the same frame again. An error of `LRG_REPLAY_ERROR_DISCONNECTED`: the match is over for this peer. While paused: `lrg_rollback_session_poll()`.
5. Signals: `player-interrupted`, `player-resumed`, `player-disconnected` (last frame that counts), `player-joined` (first frame that counts), `client-disconnected`, `state-changed`, `desync`. Do not call `advance_frame()` or `poll()` inside one.
6. Quit with `lrg_rollback_session_leave()`, so that nobody waits for the timeout (default 5 s, `set_disconnect_timeout()`).

Coming late or back: every peer adds the newcomer's address, the host (`get_host()`) calls `admit_player (slot)`, the newcomer creates `lrg_rollback_session_new_joiner (sim, transport, slot, host)`. Spectator: `add_spectator (address >= number of slots)` on any player, `lrg_rollback_session_new_spectator()` on the watcher, input `NULL`.

## Over the internet (0.44)

1. Run `lrgrelay` on a public machine (UDP 7790; `examples/deploy/`, `Network=host` in the quadlet is needed). Lobby and relay share one secret line, taken as it stands.
2. Lobby: `lrg_relay_ticket_new (secret, random_room, slot, LRG_RELAY_ROLE_PLAYER, valid_until, 0, &error)`, `to_string()`, over HTTPS with the match key. For tries: `lrgrelay ticket --room R --member N`.
3. Player: transport with key, then `lrg_nat_traversal_new (transport, relay_ip, port, ticket, &error)`, then the session. `lrg_nat_traversal_update()` every frame before the session, in menus and pauses too. Signal `peer-path`: none, relay, direct.
4. `set_direct (FALSE)` hides a player's address from the others; everything then goes through the relay.
5. The ticket's member number must be the slot given to `set_key()`. The relay's address is numeric.

Viewers in numbers: the host makes `lrg_match_broadcast_new (session, relay, port, broadcast_ticket, view_key, &error)` and calls `update()` after each `advance_frame()`; each viewer calls `lrg_match_viewer_advance()` once per fixed step with a simulation built like the players'. `view_key` is never the match key. At the end: `finish()` at the last frame, then `lrg_rollback_session_poll()` and `update()` until `is_done()`. `delay` against helpers.

A server's systems: `LrgAirNet`, `LrgElectricNet` (events in order, a state for newcomers and now and then), `LrgLifeReplicator` / `LrgLifeReplica` over `LrgMmoReplicator` pages. On a guest, switching and hurting return `FALSE`: send the wish to the host. In rollback none of them is used: register `LrgWiring`, `LrgLife` or the level's component with the simulation.

Tests: `LrgVirtualInternet` (routers by mapping and filtering rule, restarts, loss) with `_set_time_func()` of traversal, session, broadcast and viewer on its clock.

## Lag compensation

1. `lrg_lag_compensator_new (0.25)`; `add_entity()` with spheres, capsules and boxes, each on a pose (bone) and with a tag.
2. After every server step `record()` each entity's poses; `teleported` for respawns.
3. For a shot: `view_time = resolve_view_time (now, measured round trip, interpolation delay, claimed time or -1, tolerance)`, then `cast()` or `cast_all()`. Origin from the server's shooter, `ignore` the shooter.
4. `set_world()` with the static `LrgCollisionMesh`. Only for hits that happen at once, not for flying projectiles.

## Traps

- Ticks re-run on rollbacks: no sounds or particles from a tick.
- A late joiner has only what is in the registered state; test one early, it finds forgotten state.
- In a two-player split both play on alone: the lobby decides who won.
- 0.44 does not talk to 0.40 to 0.43 (UDP wire version 2), nor those to anything before 0.40.
- Tests: `LrgLoopbackNetwork` plus `lrg_rollback_session_set_time_func()` with its clock, no sleeping.
