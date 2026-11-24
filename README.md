# Ivalice Legacy

![Game](https://img.shields.io/badge/FINAL%20FANTASY%20XII-The%20Zodiac%20Age%20(PC)-1f4e79)
![Version](https://img.shields.io/badge/version-0.1.64-2e7d32)
![Players](https://img.shields.io/badge/players-1--4%20couch%20co--op-6a1b9a)
![Status](https://img.shields.io/badge/status-early%20development-c77c02)

**An overhaul for FINAL FANTASY XII THE ZODIAC AGE where preparation wins.**

Jobs combine instead of overlapping, gear changes how you play, and every enemy in the game is reshaped by hand to
test the party you bring. Legacy is a hard game for a party of four, in the spirit of FINAL FANTASY XI: slow,
strategic combat that rewards teamwork, job combinations, varied items and a different run each playthrough. Play it
solo, or as couch co-op with up to four players.

> **Early development.** Expect large changes between versions. Updates are meant to continue your existing Legacy
> campaign; if a version ever needs a restart, it will say so before you install it. There is no public download yet:
> see [Building from source](#building-from-source).

| | At a glance |
|---|---|
| **Jobs** | 12 jobs, and 66 hybrids when a character takes a second job |
| **Clan** | Montblanc's 12 ranks unlock each job's Proficiency line, in three stages |
| **Weapons** | Every weapon family has its own style of play |
| **Armour** | Heavy, light and mystic armour each defend hard against one threat |
| **Enemies** | All 911 main-game foes reshaped by hand; 29 crowned story bosses |
| **Kings** | Every rare game rules its zone until you defeat it |
| **Co-op** | Up to four players, drop in and drop out, set up entirely in game |
| **HUD** | With co-op on, Legacy's own HUD, with a colour-coded battle log and themes |
| **Saves** | `LEGCY_###` files, kept apart from your normal saves |

**Contents:** [Highlights](#highlights) · [Requirements](#requirements) · [Installing](#installing) ·
[Building from source](#building-from-source) · [Planned](#planned) · [Credits](#credits) ·
[Full feature guide](docs/FEATURES.md)

---

## Highlights

### Twelve jobs, sixty-six hybrids
Knight, Lancer, Warrior, Samurai, Hunter, Gunner, Chemist, Green Mage, Time Mage, Mystic, White Mage and Black Mage.
Each has a compact board of its own and job stat trainings that grow the stats its role uses. When a character takes a
second job, both boards fuse into **one board named for the hybrid**: Knight + White Mage is a Paladin. Every board
carries the thirteen legendary weapons, each behind its Esper.

### A Clan worth climbing
**Montblanc** awards each job its Clan **Proficiency** line, which works with any weapon. Twelve Clan ranks unlock
three stages of four levels each, so every rank is a reward. Writs arrive as key items, and the gear shows each
stage's current effect. Lines follow the job, so changing jobs never loses progress. At rank 12, a master of a
legendary weapon's family deals +25% damage with it.

### Weapons with a style of play
A gentle damage curve replaces the late-game spike. Each family fights its own way:
- **Axes** wear the foe's Defense down with every hit (**Sunder**).
- **Spears** ignore part of it, **guns** never miss (**True aim**) and ignore it all, and **poles** strike Magick
  Resist and counter on their own.
- **Katanas** chain longer combos, **greatswords** hit their target in full and everyone around it for half, and
  **fists** build up with every Attack in a row.
- **Rods** heal 20% more, **maces** burn the foe's MP, and **crossbows** and **hammers** trade speed for their status.

Downsides are fixed trades or matchups that you answer with a job, an accessory or a partner. For example, daggers and
ninja swords glance off heavy armour, guns charge slowest and spears cannot parry. A downside never fires because you
succeeded, and never grows the more you use the weapon.

No hit can be reduced to nothing by Defense, for foes or for the party. Every guard, the party's and the foes', tires
when it dodges too often.

### Armour that asks questions
105 of the 140 armour pieces gain one strategic property, such as an element ward or a stat trade, chosen for what
foes cast at that point in the story. The heavy, light and mystic armour triangle is real: each defends hard against
one threat and softly against the other. Accessories are each character's wildcard, and none of them harms its
wearer. For example, Hermes Sandals open every fight with a real Haste.

### Magick has a price
Party attack spells are tuned one by one, so they keep pace with weapons. A stronger caster pays more MP, and no spell
can pay for itself. Expose and Shear now take a real 30%, and the Technicks that wasted turns are more reliable.

### Every enemy reshaped by hand
All 911 main-game foes, from commons and bosses to hunts and the 80 rare-game Kings, were reshaped one by one: their
numbers, weaknesses, immunities, statuses, skills, AI and loot. Each foe is balanced by its own level and against the
party's whole toolkit. Bosses are memorable, phased fights, never just a longer HP bar. All 29 story bosses are
crowned, scale to your party, and reward you with their rarest steal and triple LP. More than 1,100 new behaviours
across 610 AI scripts:
- support foes rescue their allies, and packs punish a clustered party;
- wounded foes escalate, and bosses switch their moves midway;
- monster families fight in their own way.

### Kings of the zone
Every rare game is the King of its zone. It is there on every visit until you defeat it once, and only rarely returns
after that.

### Couch co-op for four
Up to four players share one game. The host's save owns the world, and each seat drives its own party member with its
own command window, target cursor and gambits, on a pad or keyboard and mouse. Guests join and leave with their own
keys, walk the towns with the party, and get their own interaction prompt.

Everything is set up in game under **Mod Config > Ivalice Legacy > Co-op**: seats, controls, HUD and play options.
There is no external configurator and no file to edit by hand. Controls can be rebound, with clash checks; a
kill-switch ends co-op at once; pads keep working when the game window loses focus. The Safety page warns when
another mod's options would break co-op, and can restore Legacy's settings. Co-op is optional: solo play is unchanged.
LAN and online are planned. Legacy does not use Ivalice Together.

### A HUD of its own
With co-op switched on, Legacy draws its own HUD over the game's: an identical command window for each seat at a
fixed slot along the bottom, the party list, Target Info and the battle log. With co-op off, the game's own HUD stays.
- **Party list:** HP turns yellow, then red, as it drops, and a member's name turns red while a foe targets them.
- **Battle log:** colour-coded, so you can read a fight at a glance. Damage you deal is amber, damage you take is red,
  healing is green, buffs are blue, ailments are violet, and loot is gold. Routine noise, such as Poison ticks and
  "target out of range", stays out of the log.
- **Treasure:** opening a chest never pauses the fight. The reward goes to the battle log.
- **Themes:** Bold Modern, Refined Vanilla and Crisp Vanilla are built in, and player-made themes drop into a folder.
  Choose one from the Mod Menu. A theme changes the look, never the layout.

### A world that grows with you
Rabanastre opens with a wider set of tools, and shops add stock as the story advances. Key ability chests always
appear, and weapons that could be found far too early now wait their turn.

### Your own save files and gambits
Legacy saves are `LEGCY_###` files, kept apart from your normal `FFXII_###` saves, with separate settings for several
companion mods. Legacy also ships its own gambit list: all 255 gambits reworded, every gambit 100 gil, sorted into 15
pages. That is why Gambit Rework is not needed. Gambits are stored by number, so check each character's gambits after
loading an older save.

**[Read the full feature guide &rarr;](docs/FEATURES.md)**

---

## Requirements

Install these with Legacy. Legacy never edits another mod's scripts or data. The only files of theirs it replaces are
their settings files.

- **FINAL FANTASY XII THE ZODIAC AGE**, Steam version 1.0.4.0, with the game language set to **English**.
- [FF12 External File Loader](https://www.nexusmods.com/finalfantasy12/mods/170) and
  [FF12 LUA Loader](https://www.nexusmods.com/finalfantasy12/mods/171) 2.0.1 with its dialog plugin.
- [The Insurgent's Forge](https://www.nexusmods.com/finalfantasy12/mods/386): Proficiency, weapon identities, damage,
  magicks and MP.
- [The Insurgent's Stat Lores](https://www.nexusmods.com/finalfantasy12/mods/299): job stat trainings.
- [Dynamic Description](https://www.nexusmods.com/finalfantasy12/mods/466) and
  [The Insurgent's Descriptive Inventory](https://www.nexusmods.com/finalfantasy12/mods/319): item and gear text.
- [Dynamic Bosses](https://www.nexusmods.com/finalfantasy12/mods/503) 1.0.2 and
  [Instanced Foes](https://www.nexusmods.com/finalfantasy12/mods/528) 1.0.1: the enemy foundation. Legacy's own enemy
  layer is built on them and edits none of their files.

**Settings owners, also required.** Legacy ships its own copy of the settings file for each of these mods, so your
normal game's settings stay as they were. The settings only take effect with the mod installed:
[The Insurgent's Bountiful Bundle](https://www.nexusmods.com/finalfantasy12/mods/185),
[Global Gameplay Settings](https://www.nexusmods.com/finalfantasy12/mods/396),
[The Insurgent's Vision](https://www.nexusmods.com/finalfantasy12/mods/220),
[Orderkeeper](https://www.nexusmods.com/finalfantasy12/mods/527) and
[The Insurgent's Manifesto](https://www.nexusmods.com/finalfantasy12/mods/218).

> Two of their options break Legacy's co-op: Vision's **No Combat Log** and Manifesto's **No Auto Pause**. Keep both
> off. The Safety page in the Co-op menu warns if either is on, and can restore Legacy's settings.

**Recommended**, and what Legacy is tested with:
[The Insurgent's Companions](https://www.nexusmods.com/finalfantasy12/mods/217) for a party of four,
[The Insurgent's Chain Benefits](https://www.nexusmods.com/finalfantasy12/mods/296),
[Hunter's Insight](https://www.nexusmods.com/finalfantasy12/mods/400),
[Second Accessory](https://www.nexusmods.com/finalfantasy12/mods/436) and
[Summons For All](https://www.nexusmods.com/finalfantasy12/mods/381). Legacy ships its own settings for Companions,
Chain Benefits and Hunter's Insight.

**Do not install these with Legacy:**
- [Gambit Rework](https://www.nexusmods.com/finalfantasy12/mods/471): Legacy ships its own gambit list in the same game
  files.
- [Ivalice Together](https://www.nexusmods.com/finalfantasy12/mods/548): Legacy's co-op replaces it, and starts
  switched off if it finds Together.
- Other content overhauls (Struggle for Freedom, The Planetary Age, Horizontal Progression Overhaul and similar): they
  replace the same game data.

Keep Bountiful Bundle's **Always Spawn Rare Game** off, or defeated Kings return on every visit.

## Installing

- **Vortex (recommended):** install the package as a mod in its own profile, so your other setups stay intact. Let
  Ivalice Legacy win every file it shares with the mods it builds on, then deploy. Those files belong to Stat Lores,
  Dynamic Description and Descriptive Inventory, plus the settings files of Bountiful Bundle, Global Gameplay
  Settings, Vision, Orderkeeper, Manifesto, Companions, Chain Benefits and Hunter's Insight. Dynamic Bosses and
  Instanced Foes stay exactly as their authors ship them. Legacy replaces none of their scripts; the only Dynamic
  Bosses file it wins is the settings file (`config/DynamicFoes/modMenu.json`), which limits Dynamic Bosses to ordinary
  foes.
- **Manually:** copy the package's `mods` and `x64` folders into the game folder, merging them with the existing ones.

**Uninstalling:** disable the mod in Vortex, or delete only the files that came from the package and keep the rest of
the `mods` and `x64` folders. Your normal saves are never touched. Licenses bought on Legacy boards stay bought.

## Building from source

This repository contains only Ivalice Legacy's own code and patch definitions. No game files are included: packages
are built from your own installed game. You need Python 3.10 or newer, with no other packages.

```
python -m ivalice_legacy build --game "<game folder>"              # shops, loot, Kings, magicks, saves
python -m ivalice_legacy build-base-jobs --game "<game folder>"    # the twelve jobs
python -m ivalice_legacy build-arsenal --game "<game folder>"      # weapons and armour
python -m ivalice_legacy build-proficiency --game "<game folder>"  # Clan Proficiency
```

Each command writes a zip plus a manifest of file hashes to `dist/`. A build stops with an error if your game files
differ from the supported version, or if another mod already replaces the same data.

These commands build the systems as separate component packages. The combined 0.1.x release, which also holds the
enemy rework and the co-op module, cannot yet be rebuilt from this repository alone. A single build command for the
whole release is planned before the first public download.

The co-op module (`native/coop/`) builds separately, with its own pinned MSYS2 UCRT64 toolchain: see
[native/coop/README.md](native/coop/README.md).

Run the tests with `python -m unittest discover -s tests`. Set `IVALICE_LEGACY_GAME` to your game folder to include
the full build tests. The Lua tests need [Lupa](https://pypi.org/project/lupa/).

<details>
<summary>Repository layout</summary>

| Path | Contents |
|---|---|
| `patches/` | Readable patch definitions: what changes, plus hashes of the expected source and result |
| `ivalice_legacy/` | Archive reader, file formats, writers and the build commands |
| `package/` | Lua runtime and configuration shipped with the game package |
| `package_base_jobs/`, `package_arsenal/` | Documentation and changelogs for jobs and weapons |
| `prototypes/` | Lua for Proficiency, weapon identities, the MP economy and the damage formula |
| `native/hybrid_boards/` | The fused hybrid-board core and its build tools |
| `native/coop/` | The co-op module: input, session, menus, Wait, the overlay HUD and themes (C++, with its own README) |
| `tests/` | Tests for the writers, the Lua modules, the co-op module and the full builds |
| `docs/` | The feature guide and the HUD theme documentation |

</details>

## Planned

- LAN and online co-op, with drop-in joining over a network. The couch build leaves room for it.
- Job-tied stat growth: level-ups that follow the current job, as in FINAL FANTASY XI (decided, not yet built).
- Each King's own fight and reward, and a reworked Clan Centurio with its hunts.
- Job armour lines with their own immunities, and more gear with real trade-offs.
- A signature command for every hybrid.
- Boss phases and group roles beyond the current strategies.
- Extra packs and placements from the enemy rework's optional extra layer, once they are proven in play.
- Espers, exploration and the Bazaar revisited.
- Progression paced so that preparation matters more than grinding.

## Credits

The file formats build on the FFXII modding community's work, including The Insurgent's Workshop and Toolkit (Xeavin),
the FF12 External File Loader and Lua Loader (ffgriever), FehDead's dialog system, and VBFTool (topher-au). Thanks to
the authors of the mods Legacy builds on, listed under [Requirements](#requirements). The co-op module statically
links SDL2 and MinHook; their licences ship with it in `native/coop/THIRD_PARTY_NOTICES.txt`.

FINAL FANTASY XII is a trademark of Square Enix. This is an unofficial fan project, and no game files are distributed
here.
