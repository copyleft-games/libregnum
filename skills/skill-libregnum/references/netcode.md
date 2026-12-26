# Netcode (0.40)

Full pages: `docs/guides/multiplayer.org`, `docs/modules/replay/rollback.org`, `docs/modules/replay/udp-transport.org`, `docs/modules/net/lag-compensation.org`. Runnable: `examples/netcode-demo.c`, `examples/lag-compensation-demo.c` (headless, exit 1 on failure).

## Choose

- 2 to 8 players, quick, small state, friends: `LrgRollbackSession` between the players.
- Strangers, shooters, anything ranked: a server that decides, `LrgLagCompensator` for shots.
- Hundreds in one world: the MMO module. Turns or chat: `LrgNetServer` / `LrgNetClient` (TCP).

## Rollback session

1. The game must be deterministic first (`docs/modules/replay/determinism.org`): logic in the `LrgSimulation` `tick` signal, every changed object registered.
2. `lrg_udp_transport_new()`, then `set_key (transport, my_slot, key)`, then `add_peer()` for everybody. The key comes from `lrg_udp_transport_generate_key()` in the lobby, over TLS, one per match. Key before peers.
3. `lrg_rollback_session_new (sim, transport, my_slot)`; `set_player_vacant()` for empty slots, the same on every peer.
4. Each frame `lrg_rollback_session_advance_frame (session, input, &error)`. `FALSE` without an error: draw the same frame again. An error of `LRG_REPLAY_ERROR_DISCONNECTED`: the match is over for this peer. While paused: `lrg_rollback_session_poll()`.
5. Signals: `player-interrupted`, `player-resumed`, `player-disconnected` (last frame that counts), `player-joined` (first frame that counts), `client-disconnected`, `state-changed`, `desync`. Do not call `advance_frame()` or `poll()` inside one.
6. Quit with `lrg_rollback_session_leave()`, so that nobody waits for the timeout (default 5 s, `set_disconnect_timeout()`).

Coming late or back: every peer adds the newcomer's address, the host (`get_host()`) calls `admit_player (slot)`, the newcomer creates `lrg_rollback_session_new_joiner (sim, transport, slot, host)`. Spectator: `add_spectator (address >= number of slots)` on any player, `lrg_rollback_session_new_spectator()` on the watcher, input `NULL`.

## Lag compensation

1. `lrg_lag_compensator_new (0.25)`; `add_entity()` with spheres, capsules and boxes, each on a pose (bone) and with a tag.
2. After every server step `record()` each entity's poses; `teleported` for respawns.
3. For a shot: `view_time = resolve_view_time (now, measured round trip, interpolation delay, claimed time or -1, tolerance)`, then `cast()` or `cast_all()`. Origin from the server's shooter, `ignore` the shooter.
4. `set_world()` with the static `LrgCollisionMesh`. Only for hits that happen at once, not for flying projectiles.

## Traps

- Ticks re-run on rollbacks: no sounds or particles from a tick.
- A late joiner has only what is in the registered state; test one early, it finds forgotten state.
- In a two-player split both play on alone: the lobby decides who won.
- Protocol 2 does not talk to libregnum before 0.40.
- Tests: `LrgLoopbackNetwork` plus `lrg_rollback_session_set_time_func()` with its clock, no sleeping.
