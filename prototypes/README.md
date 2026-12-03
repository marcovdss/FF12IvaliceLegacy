# Combat modules and diagnostics

Lua modules that run on top of [The Insurgent's Forge](https://www.nexusmods.com/finalfantasy12/mods/386). Some ship
in Legacy packages, others are diagnostics or experiments kept out of the normal build.

Files named `forge_<group>_<n>.lua` are Forge adapters. Each one is installed as
`x64/scripts/config/TheInsurgentsForgeConfig/functions/<n>.lua`, loads the installed Forge original for function `n`,
runs it first, and only then hands the result to a Legacy module. They do nothing outside a Legacy campaign (a
`LEGCY_###` save on the pinned executable).

## Shipped

| File | What it does |
|---|---|
| `proficiency.lua` | Clan Proficiency rules: 12 Clan ranks give 3 stages of 4 levels for each job's line, and Montblanc's lines |
| `proficiency_runtime.lua` | Shared runtime for the `forge_proficiency_*` adapters: 165 physical hits, 240 dodge/parry/block/counter, 110 healing, 127 potions, 170 magick damage, 182 on-hit statuses, 22 evasion, 222 target set-up |
| `hybrid_proficiency.lua` | The 66 hybrid lines |
| `family_identities.lua` | Weapon family styles (Sunder, Pierce, Unseen, True aim, Afflict, Spellbreak, Mend, Counterflow, Chain), applied by `forge_family_*` and the Proficiency adapters |
| `damage_formula.lua`, `forge_damage_126.lua` | Damage formula: attack minus defence, never below a quarter of the attack (half for foes hitting the party). 126 covers formula 23 (axe, hammer, hand-bomb) |
| `mp_economy.lua` | MP costs by caster strength, and the cap on MP returned per cast |
| `accessory_effects.lua`, `forge_accessory_*` | Accessory effects |
| `status_resist.lua`, `forge_resist_324.lua` | Status resistance on bosses, hunts and Kings; 324 is `config/TheInsurgentsForgeConfig/functions/324.lua` |
| `forge_guard_41..43.lua` | Guard fatigue: each avoid in a row lowers the next evade |
| `attack_area_filter.lua`, `forge_filter_228.lua` | Attack hits bystanders only for party greatswords |
| `clan_rank.lua` | Reads the Clan rank the way the game computes it (see below) |
| `number_colors.lua`, `IvaliceLegacyNumberColors.lua` | Damage number colours |
| `target_info_scale.lua`, `IvaliceLegacyTargetInfo.lua` | Smaller native Target Info window |

The rewarded Clan rank is stored beside the save under `IvaliceLegacyProficiency`. Leaving the Clan hall
(location 302) with an unclaimed rank makes Montblanc hand it over in the game's own dialogue windows.

## Diagnostics and experiments

Not in the normal build. They log to `hook.log` and, except where noted, never write game state.

- `clan_diagnostic.lua` + `forge_diagnostic_171.lua`: logs ordinary Attacks by character, job pair, weapon and
  formula, plus the Clan rank once per load.
- `foe_profile_diagnostic.lua` + `forge_diagnostic_113.lua`: foe profile, charge and hit observers.
  `forge_diagnostic_261.lua` adds one line per cast that reaches Forge's `onCastEnd`.
- `charge_pushback_probe.lua`: tests whether lowering a foe's current charge (battle unit +0x768) sticks. This one
  writes, at most 12 times per load.
- `attack_area_probe.lua`: one line per Attack hit, target or bystander.
- `clan_pursuit.lua` + `forge_pursuit_66.lua`: an early Hunter line, +25% dagger damage on an ailing target.
- `clan_status.lua`, `clan_ledger.lua`: Clan experiments, not wired in.

## Clan rank

The game doesn't store a rank. `0x315390` checks the save against a 12-row table at `0xD105D0` (Clan points, marks,
Den count), from rank 12 down. Clan points are a u32 at save offset `0xBA68`, marks come from the read-only counter
`0x316480`, and the Den count is 30 bits at `0xBA44`. `clan_rank.lua` repeats that rule rather than calling the
function, because its Den helper `0x316930` writes state. Four table rows are pinned, so another executable is refused.

## Tests

`tests/test_*` cover these modules with Forge-shaped fakes. The Lua tests need [Lupa](https://pypi.org/project/lupa/).
