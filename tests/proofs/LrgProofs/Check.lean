/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import LrgProofs.Impulse
import LrgProofs.Contact
import LrgProofs.Damping
import LrgProofs.Compliance
import LrgProofs.Step
import LrgProofs.Mass
import LrgProofs.Balance
import LrgProofs.Kept
import LrgProofs.Given
import LrgProofs.Heat

/-! Fails when any theorem of `Lrg` leans on an axiom that is not one of Lean's own three:
`sorry` is one (`sorryAx`), and so is `native_decide`.  Prints them all when asked:
`lake env lean LrgProofs/Check.lean`. -/

open Lean Elab Command

run_cmd do
  let env ← getEnv
  let allowed : List Name := [``propext, ``Classical.choice, ``Quot.sound]
  let mut n : Nat := 0
  let mut bad : Array MessageData := #[]
  for (name, info) in env.constants.toList do
    if (`Lrg).isPrefixOf name && !name.isInternal then
      match info with
      | .axiomInfo _ => bad := bad.push m!"{name} is an axiom"
      | .thmInfo _ | .defnInfo _ | .opaqueInfo _ =>
        n := n + 1
        let used ← liftCoreM (collectAxioms name)
        for a in used do
          unless allowed.contains a do
            bad := bad.push m!"{name} uses {a}"
      | _ => pure ()
  if n < (40 : Nat) then
    throwError "only {n} names of Lrg were found: this check sees nothing"
  unless bad.isEmpty do
    throwError "not proved: {bad}"
  logInfo m!"{n} definitions and theorems, no sorry, no axiom of our own"
