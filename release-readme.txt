ZX Recomp
=========

Turns your own copy of a supported ZX Spectrum game into a native Windows game: the Z80
code is translated to C and compiled on your PC. No game is included: you need the game's
tape (.tzx, .tap) or a snapshot of it (.z80, .sna, .szx).

Enhanced: the games painted again
---------------------------------
The games have up to three graphics modes, and you go from one to the next at any moment:
- Classic: as on the Spectrum.
- Clash fix (the games that need it): the same, but the sprites keep their own colours in front of the scenery.
- ENHANCED (every game): every drawing painted again dot by dot in 256 colours, the
  characters, the enemies, the objects, the rooms and the panels, in the colours things really
  have, with light and shade; no colour clash; and the painted backgrounds behind. (In Elite the
  ships, the stations and the rocks are solid, lit by the system's sun, in place of their lines.)
The game underneath is always the original, at its own speed: only what you see changes.
To choose it: in the launcher, "Graphics" in a game's options (Y, or Tab on the keyboard) or, for every
game, in the menu (START, or Esc); while you play, F10 (or F3), a click of the right stick, or Graphics
in the game's menu (Esc). The games start in Classic until you choose, and remember your choice.

How to use
----------
1. Run "ZX Recomp.exe". It opens full screen (F11 or Alt+Enter: in a window) and works with a
   game controller, the keyboard or the mouse. At the bottom, the buttons and keys for what you
   can do there: the controller's while you use it, the keyboard's after a key or a click.
2. Your games. START (Esc on the keyboard, or a right click) opens the menu: in "Games folder"
   choose the folder where you keep your games: the launcher looks in it and its subfolders for
   the supported games and builds each one it recognises. The known releases (the TOSEC dumps)
   are found whatever their names; any other copy by the game's name in the file name (TOSEC
   names work as they are, also inside zip files). It looks again each time it starts, and
   with "Search the folder again" in the menu. Or one game at a time: show "Not built yet"
   (step 3), choose the game, A (Enter, or a click on it) and pick your tape or snapshot of it:
   the game is built in a few seconds. While the launcher searches or builds, the line at the
   bottom says what it is doing. The pictures of the games are downloaded once from the ZX
   Spectrum archives of ZXInfo and World of Spectrum and kept in the screens folder (without the
   internet each game shows its title until then). If your games are in a Batocera or RetroBat
   roms folder, the launcher uses its gamelist.xml instead: the scraped pictures, the fanart
   behind the page, the description and facts, and the game's video, which plays in place of
   its screen a moment after you choose it.
3. Choose and play. Left/right choose a game (or a click, or the mouse wheel), A plays it (Enter,
   or a click on the game chosen). LT/RT jump to the letter before or after (to the year or the
   publisher, in those orders); on the keyboard type a game's first letter, again for the next one.
   SELECT (F2 on the keyboard) makes the game chosen a favourite, or no longer: a star on it, and
   the favourites come first (not in Recent). Above the games, two filters: which games (ready to
   play, recent, not built yet) and their order (title, year, publisher, last played). LB/RB (Page
   Up/Down) light one, up/down change it, and the games follow at once; with the mouse, click a
   filter, its arrows, or turn the wheel over it. Next to the game: its facts, with how long you
   have played it.
   A snapshot starts the game where it was taken. A game with a save state shows Continue
   next to Play, with the slot and the day under it: X (Space on the keyboard) starts the game from
   the slot saved last.
4. Options. Y (Tab on the keyboard) opens the game's options: what it starts with (full screen,
   the graphics (Classic, Clash fix, Enhanced), the background, the border, the music, stereo, the shader, in the
   games that have them; "Bezel (full screen)": the game inside a television with the box's
   art around it at full screen, a frame of The Bezel Project, downloaded from its GitHub
   pages the first time you switch it on, kept in the bezels folder, not part of ZX Recomp),
   its cheats (those on start with the game every time), your copy of
   it (choose another) and building it again from it, and its controls. Up/down choose,
   left/right or A change, B (Esc, Backspace or a right click) goes back. The menu (START) has
   what every game starts with, "Menu music" (the launcher's own tune, on or off: it stops while
   a game or a video plays; off at first when your games have Batocera's videos), the games
   folder, "Build every game again" (after updating ZX
   Recomp, so that every built game gets its fixes), About, and the way out to the desktop.
   Many games keep their record (high score or table of names) from one session to the next, in
   <Title>.hiscore next to the game; not when a cheat has been on.
5. The built games are all in the Games folder, Games\<Title>.exe, and also run on their own;
   next to each one its own files, named after it: <Title>.zxbg (the backgrounds), <Title>.ini
   (what you chose in its menu) and <Title>.hiscore. SDL3.dll, librashader.dll and the shaders
   folder sit there once for all of them: a game copied elsewhere needs those three and its own
   files next to it. Games built by an older ZX Recomp, each in a folder of its own, go on
   working there; "Build every game again" moves them into Games, keeping their choices and
   records. Your launcher choices are kept in settings.json next to the launcher. A new version
   of ZX Recomp, at its first start, builds again the games it changed (its fixes reach them),
   then looks in your games folder for the games it now supports.

Recomp Launcher
---------------
ZX Recomp can be installed and started from Recomp Launcher (recomplauncher.com): recomplauncher.json, next to
ZX Recomp.exe, tells it what to ask for (the folder with your games), how to build them (ZX Recomp.exe --prepare
<folder>: the same search as the menu's, without a window) and how to start the launcher. It lists the games too,
each a game of its own there whose Play opens the launcher on that game (--select <id>). Started that way, the
settings, the built games and their records are kept in Recomp Launcher's data folder for ZX Recomp.

Supported games and releases
----------------------------
The releases are named as in the TOSEC collection (its 2023 and 2025 sets have the same
files; only the [a] numbers of the other dumps differ). The launcher checks the code, not the
file: the .tap and [a] dumps of a release, and re-releases with the same code, work too.
- Jetpac (Ultimate Play the Game, 1983): "Jet Pac (1983)(Ultimate Play The Game)(16K)", and
  its [a2] dump ([a] in TOSEC 2023), which has different code
- Scuba Dive (Durell Software, 1983): "Scuba Dive (1983)(Durell)"
- Manic Miner (Bug-Byte Software, 1983): "Manic Miner (1983)(Bug-Byte)"
- Jet Set Willy (Software Projects, 1984): "Jet Set Willy (1984)(Software Projects)"; no code
  card needed (the colour code check is skipped)
- Alien 8 (Ultimate Play the Game, 1985): "Alien 8 (1985)(Ultimate Play The Game)", also the
  Ricochet, ABC Soft and Dro Soft re-releases (the copy protection is skipped)
- Hungry Horace (Melbourne House, 1982): "Hungry Horace (1982)(Sinclair Research)(16K)"
- Horace Goes Skiing (Melbourne House, 1982): "Horace Goes Skiing (1983)(Sinclair Research)(16K)"
- Horace and the Spiders (Sinclair Research, 1983): "Horace & the Spiders (1983)(Sinclair Research)(16K)"
  as .tzx or .z80, also its [a] dumps and the Investronica re-release "Horacio y las Arañas"
- Ant Attack (Quicksilva, 1983): "Ant Attack (1983)(Quicksilva)"
- Knight Lore (Ultimate Play the Game, 1984): "Knight Lore (1984)(Ultimate Play The Game)",
  also the Ricochet and Dro Soft re-releases
- Head over Heels (Ocean, 1987): "Head over Heels (1987)(Ocean)(48K-128K)[aka Foot and Mouth]"
- Atic Atac (Ultimate Play the Game, 1983): "Atic Atac (1983)(Ultimate Play The Game)" (the
  copy protection is skipped)
- Lunar Jetman (Ultimate Play the Game, 1983): "Lunar Jetman (1983)(Ultimate Play The Game)"
  and its [a] dumps, which have slightly different code
- Pssst (Ultimate Play the Game, 1983): "Pssst (1983)(Ultimate Play The Game)(16K)", also its
  [a] dumps and the Sinclair Research re-release
- Bruce Lee (U.S. Gold, 1985): "Bruce Lee (1985)(U.S. Gold)" as .tzx, also its [SpeedLock 1] .tzx,
  the Erbe re-release with SpeedLock 1 and Disprosoft's (BR); and its [a] release, the same game
  built another way: the [a] .z80 and .tap, the [a3], [a4] and [a5] .z80 and two hacked tapes
  (TOSEC's other dumps have other code or blocks that cannot be read)
- Sabre Wulf (Ultimate Play the Game, 1984): "Sabre Wulf (1984)(Ultimate Play The Game)" as .tzx,
  also its [a2] .tzx, its [a] .tap and the Dro Soft re-release (TOSEC's main .tap, .z80 and .sna
  have other code)
- The Trap Door (Piranha, 1986): "Trap Door, The (1986)(Piranha)" as .tzx or .z80 (its .tap does
  not load), also its [a] dumps and the Alternative, Z Cobra and System 4 re-releases
- Skool Daze (Microsphere, 1984): "Skool Daze (1984)(Microsphere)"
- Back to Skool (Microsphere, 1985): "Back to Skool (1985)(Microsphere)" as .tzx, also its [a]
  .tzx, the Alternative and Serma ("Play Schweppes") re-releases, the Satansoft .tap and some .z80
- Underwurlde (Ultimate Play the Game, 1984): "Underwurlde (1984)(Ultimate Play The Game)" as .tzx
  or .tap, also its [a2] .tzx ([a] in TOSEC 2025), its [a] .tap and its [a] .z80 dumps (the main
  .z80 and the [t] .tap have other code)
- The Way of the Exploding Fist (Melbourne House, 1985): "Way of the Exploding Fist, The
  (1985)(Melbourne House)" as .tzx, .tap or .z80, also its [a] and the Ricochet and Dro Soft
  re-releases (the Erbe re-releases have other code)
- Batman (Ocean, 1986): "Bat Man (1986)(Ocean)(48K-128K)" as .tzx (= "Batman (Europe)"), also its
  [SpeedLock 1] and [SpeedLock 4] .tzx, "v1", "v2" and "v3", the Erbe and Hit Squad re-releases and
  some other dumps (its three .z80 have no 128K music: no AY); not "Batman - The
  Movie", another game
- Movie (Imagine, 1986): "M.O.V.I.E. (1986)(Imagine)" as .tzx (= "Movie (Europe)"), also its [a],
  [a2], [a3] and [a6] .tzx, the Erbe re-release and some other dumps
- Cookie (Ultimate Play the Game, 1983): "Cookie (1983)(Ultimate Play The Game)(16K)" as .tzx, .tap
  or .z80, also its [a] dumps and the Sinclair Research and Svenska re-releases
- Firelord (Hewson Consultants, 1986): "Firelord (1986)(Hewson Consultants)" as .tzx, also its sides
  A and B, its [a] and [cr] .tap and the Erbe, IBSA and Players re-releases (its main .tap, .z80 and
  [a2] dumps have other code)
- Mikie (Imagine Software, 1985): "Mikie (1985)(Imagine)" as .tzx or .tap, also its [SpeedLock 1],
  [a], [a2] and [a3] dumps (not the .z80, taken in the middle of a game, nor "Mikie (Europe)", the
  [a5] dump: a save of a running game)
- The Great Escape (Ocean, 1986): "Great Escape, The (1986)(Ocean)" as .tzx (= "Great Escape, The
  (Europe)"), also the Erbe re-releases and its [a], [a2], [cr] .tap and [a], [a2], [a3] .z80 (not
  the SpeedLock tapes, the main .tap nor the main .z80)
- Frankie Goes to Hollywood (Ocean, 1985): "Frankie Goes to Hollywood (1985)(Ocean)" as its
  [SpeedLock 1], [a] or [a2] .tzx (= "Frankie Goes to Hollywood (Europe)"), .tap or .z80
- Zombie Zombie (Quicksilva, 1984): "Zombie Zombie v2 (1984)(Quicksilva)" as .tzx, also its [a2]
  .tzx ([a] in TOSEC 2025) and the first version's .tap
- Pyjamarama (Mikro-Gen, 1984): "Pyjamarama (1984)(Mikro-Gen)" as .tzx (= "Pyjamarama v2"),
  also its [a2] .tzx ([a] in TOSEC 2025), the trade copies and the [a] .tap; and the first
  version: "Pyjamarama v1" and the [a] .tzx (as "Pyjamarama (Europe)" of the Batocera and
  RetroBat packs); not the main .tap or the .z80
- IK+ (System 3, 1987): "IK+ (1987)(System 3)(48K-128K)[aka International Karate+]" as .tzx,
  also the Spanish IBSA tape, the Hit Squad compilation and TOSEC's "International Karate
  (1985)(System 3)" files that are IK+ ((48K-128K) .tzx, .tap and .z80); not IK+'s .tap
- Saboteur! (Durell Software, 1985): "Saboteur! (1985)(Durell)(Side A)" (also its side B and
  [a2], and the Encore re-release; TOSEC's plain "Saboteur! (1985)(Durell)" is a pirate copy,
  with the same code)
- Saboteur II (Durell Software, 1987): the 48K version, Encore's re-release "Saboteur II
  (1989)(Encore)(48K-128K)", also Durell's "(48K-128K)[tr pl]" tape (in English all the same)
  and untagged "(48K-128K).tap" and the Erbe re-release; the main "(48K-128K).tzx" is the 128K
  version, which needs a 128K Spectrum
- Daley Thompson's Decathlon, day 1 and day 2 (Ocean, 1984): "Daley Thompson's Decathlon
  (1984)(Ocean)" as .tap, both days on one tape (= "Daley Thompson's Decathlon (Europe)"), for
  both games; also each day's own .tzx and .z80 ("- Day 1", "- Day 2"), the Zafi Chip
  re-releases and some [a] dumps (not those SkoolKit cannot load)
- Pentagram (Ultimate Play the Game, 1986): "Pentagram (1986)(Ultimate Play The Game)" as
  .tzx (= "Pentagram (Europe)"), also its .z80 snapshots and three hacked .tap releases (one
  translated into Russian); not the .tap and the [a] .tzx, whose loader SkoolKit cannot finish
- Monty on the Run (Gremlin Graphics, 1985): "Monty on the Run (1985)(Gremlin Graphics)" as .tzx
  (= "Monty on the Run (Europe)") or .z80, also its sides A and B, the Kixx re-release, its [a]
  .tap and most [a] dumps (not the main .tap, the [a2] .tap, one [a] .tzx nor the .scl)
- Chuckie Egg (A'n'F Software, 1983): "Chuckie Egg (1983)(A'n'F)" as .tzx or .z80, also its [a],
  [a2], [a3] and [a4] dumps and the Pick & Choose re-release (not the main .tap, the [a2] .z80 nor
  the .scl)
- Cyclone (Vortex Software, 1985): "Cyclone (1985)(Vortex)" as .tzx, .tap or .z80, also the
  Sinclair User covertape, its [a] .tzx and [a4] .z80 (not its sides A and B nor the other [a]
  dumps: their code differs)
- Elite (Firebird, 1985): the 48K original, "Elite (1985)(Firebird)[SoftLock].tzx" (side A; =
  "Elite (Europe)") and "[Lenslok].tzx" (side B), also the "(48K-128K)" .tap and [Lenslok] .tzx
  and the [a3] and [a4] .z80 (no Lenslok needed); not the "(128K)" re-release, another program
- R-Type (Electric Dreams, 1988): "R-Type (1988)(Electric Dreams)" as .tzx (= "R-Type (Europe)"),
  also its [a2] and [a3] .tzx; not the .tap nor the [a] .tzx, and no snapshot (the levels come
  from the tape)
- Dizzy (Code Masters, 1987): "Dizzy - The Ultimate Cartoon Adventure (1987)(Code Masters)" as
  .tzx, also its [a] and [h Bill Gilbert, 1988] .tzx, its .z80 and [a] .z80 snapshots and the Your
  Sinclair covertape; not the .tap (= "Dizzy - The Ultimate Cartoon Adventure (Europe)") nor the
  (128K) .z80, cracked copies in which no life is ever lost
- Treasure Island Dizzy (Code Masters, 1988): "Dizzy 2 - Treasure Island Dizzy (1989)(Code
  Masters)(48K-128K)" as its [a], [a2] or [a3] .tzx (= "Dizzy II - Treasure Island Dizzy
  (Europe)"), also the (128K) .tap and the (48K-128K) .z80 snapshots (those without the 128K's
  music: no AY); not the main .tzx
- Fantasy World Dizzy (Code Masters, 1989): "Dizzy 3 - Fantasy World Dizzy (1989)(Code
  Masters)(48K-128K)" as .tzx (= "Dizzy III - Fantasy World Dizzy (Europe)"), also its [a] and
  [a2] .tzx and the (128K) .tap; no snapshot
- Tornado Low Level (Vortex Software, 1984): "T.L.L. (1984)(Vortex)[aka Tornado Low Level]" as
  .tzx ([a3] in older TOSEC sets; = "T.L.L. - Tornado Low Level (Europe)"), .tap or .z80, also
  its [a] and [a2] .z80 (not the .sna release nor the other [a] dumps: their code differs)
- Trashman (New Generation Software, 1984): "Trashman (1984)(New Generation)" as .tzx (= "Trashman
  (Europe)") or .z80, also its [a] and [a2] dumps, the Spanish Microbyte re-release ("Basurero") and
  the [h Taktsoft] .tap (not the main .tap nor the French version: their code differs)
- Travel with Trashman (New Generation Software, 1984): "Travel with Trashman (1984)(New Generation)"
  as .tzx or .tap, also its [a] .tzx (= "Travel with Trashman (Europe)") and .z80 and the [h Vito
  Bianco] .tap (not the main .z80, the [b] .tzx nor the Timex version)
- Tir Na Nog (Gargoyle Games, 1984): "Tir Na Nog (1984)(Gargoyle Games)[aka Arabesque]" as .tzx, .tap
  or .z80, also its [a] dumps, the Sinclair User covertape and the Rebound and Dro Soft re-releases
- Gunfright (Ultimate Play the Game, 1985): "Gunfright (1985)(Ultimate Play The Game)" as .tzx or .tap,
  also its [a] dumps and two hacked .tap releases
- Booty (Firebird, 1984): "Booty (1984)(Firebird)" as .tzx, .tap or .z80, also its [a] dumps
- Bugaboo (The Flea) (Quicksilva, 1983): "Bugaboo the Flea (1983)(Quicksilva)" as .tzx, .tap or .z80, also
  its [a] dumps and Investronica's Spanish "Pulga, La"
- Short Circuit (Ocean, 1987): the 48K version, "Short Circuit (1987)(Ocean)" as .tzx with both parts on
  it, also its [a] .tzx ([a2] in TOSEC 2023); no .tap nor snapshot. For the music on the AY chip keep the
  "(128K)" release's .tzx too, in the same folder or in one named like the game beside it
- Hyper Sports (Imagine, 1985): "Hyper Sports (1985)(Imagine)" as .tzx, also its [SpeedLock 1] tapes and
  the Erbe re-release; no snapshot

Each game's page lists the releases it knows. Another release (another publisher, a
compilation, a cartridge dump) may have different code: the launcher tries every release it
knows and, if none matches, says so instead of building a broken game.

In the games
------------
- The real 48K's timing, the screen's memory contention included: the games run and slow down
  as on the original, and the border's colour changes show where the beam was (stripes, flashes)
- PC keys match the Spectrum's (Shift = CAPS SHIFT, left Ctrl = SYMBOL SHIFT)
- Saving to tape (Elite's commander): the game's own save goes to "<game>.tap" next to it, and
  loading reads it back, block after block as a tape would
- Levels from the tape (R-Type): each level loads at once from the tape file the game was built
  from, when the game asks for it
- Joystick: a game controller (Xbox, PlayStation, Switch, 8BitDo and the others SDL knows; A
  is the bottom button whatever its label), or arrows + right Ctrl
- Esc, or BACK + START on the controller: the menu (the game waits; START and BACK alone act
  when you let go of them, so opening the menu never does anything else). Shader, graphics
  (Classic, Clash fix, Enhanced), background, music, stereo, rumble (the controller shakes when you lose a life, take a blow...;
  on until you turn it off), border, full screen, the bezel (when the launcher gave the game
  one: its Bezel option), keys and controller, quit. Arrows or d-pad
  to choose and change, Enter or A, Esc or B back to the game. Mouse: right click opens
  and closes it, point and click to choose and change
- Cheats: the menu's Cheats item opens their page (infinite lives and the like, from the
  emulators' trainers, and a few found in the games' code; each game its own, all off at start;
  Esc or B back to the menu)
- F1 shows the game's keys and what the controller does (the game waits; F1 or Esc to go on;
  up and down scroll it where there is more than fits)
- Music: the music of Manic Miner and Jet Set Willy, the tunes of Gunfright, Booty, Bugaboo, Short Circuit
  and Hyper Sports, Scuba Dive's, Ant Attack's and Chuckie
  Egg's tunes, the first two Dizzy games' title tunes, Travel with Trashman's tune and the Horace games' bells and warning notes on a synth, Jetpac's laser, explosions and
  rocket as new sounds, and back to the beeper
- IK+'s music and sounds on the 128K's AY chip, as on a 128K or a 48K with an AY interface (a plain
  48K plays nothing)
- Batman's, Treasure Island Dizzy's and Fantasy World Dizzy's 128K music on the AY chip: the menu's Music
  (or F7) goes Beeper, Synth (Batman's tunes, Treasure Island Dizzy's title tune) and AY; with AY the game plays
  its music as on a 128K. Turned to AY during a game, the music starts with its next tune
- Short Circuit's 128K music on the AY chip too, when the launcher found the 128K release's tape beside the
  game's (see above)
- Stereo (off at first, in the menu or the launcher's options; in most games): the sounds from
  where they happen on the screen, on the beeper too (the player's steps, jumps and shots, the
  enemies' deaths, a blow where it lands), and with the music on the synth its voices
  and drums spread left and right (Bruce Lee, The Great Escape, Manic Miner, Mikie, Saboteur II,
  The Trap Door, Zombie Zombie, the first two Dizzy games' title tunes), and the AY's channels
  left, middle and right (IK+, Treasure Island Dizzy, Fantasy World Dizzy). The music stays in
  the middle. Not in the games whose player is always in the middle of the screen
- Backgrounds: painted pictures behind the game, always there in Enhanced and, in Classic and Clash
  fix, when you switch them on (Background, F4; not in Ant Attack, Gunfright,
  Hyper Sports, Short Circuit, Tir Na Nog, The Trap Door and Zombie Zombie, whose
  walls and floors are painted in Enhanced only, nor in Frankie, Mikie and Skool Daze). Many games with one for each room, level or zone; in many of them the scene lives
  (torches, stars, dripping water, birds..., see each game below), the water of Cyclone and Tornado
  Low Level moves with its waves. Elite: a planet of its own for every system, its sun, and the stars turning
  with the ship; ships and stations hide what is behind them
- Shortcuts for the menu's items: F2 next shader, Shift+F2 list of shaders (also Enter on the
  menu's Shader), F5 reload
  shaders, F3 or F10 graphics (Classic, Clash fix, Enhanced: those the game has), F4 background,
  F6 border (Full as on a TV, Mini, None), F7 music, F11 or Alt+Enter full screen, Pause
  to pause
- Save states: four slots for each game. The menu's Save state and Load state (left and
  right choose the slot), or F8 to save and F9 to load the slot chosen. In the launcher,
  Continue (X, or Space) starts the game from the slot saved last. They are the files
  "<game>.state1" to ".state4" next to the game, kept when the game is built again (a slot
  saved by an older build of the game cannot be loaded: it says so)
- Controller: right stick left/right = shader, right stick click = graphics (Classic, Clash fix, Enhanced)
- The Spectrum's keyboard on the screen, for who plays with the controller only: BACK opens and
  closes it, in every game, and it opens by itself where a game asks for a word (names in the high
  scores, the blackboards, mission codes, the cast's names in Skool Daze and Back to Skool). Stick or
  D-pad to choose, A to press, X ENTER, B delete (not in Firelord nor on a blackboard, where the game has
  no delete), Y space; CAPS and SYM stay for the next key. The game goes on meanwhile. It is in the
  border, or see-through over the game when the border is off (F6). Where a game asks for a
  number or a letter, only those to choose from come up, at the top
- In Elite, Back to Skool and Ant Attack the left trigger, held, gives the buttons the game's other
  commands, listed on the screen
- Run with --clash to start with the colour clash fix on, --fullscreen in full screen

Jetpac: 1/2 players, 3 keyboard, 4 Kempston joystick, 5 start; the tapes' menu starts on
Kempston. Keys: Z/C/B/M left, X/V/N right, row A-L fire, row Q-P thrust. F4: a picture of space
behind each wave, its stars twinkling, and now and then a shooting star; below, the planet's
horizon, a moon base far off with its dish turning, and the launch tower by the rocket; the
scores on a control panel.
Scuba Dive: 1-4 skill level, Z/X turn, Space accelerate, Symbol Shift (left Ctrl)
decelerate. S and L (score table on tape) are not supported. Controller: stick or D-pad
left/right turn, up or A faster, down or B slower, LB/RB turn, START = skill 1. F4: a sea behind
the water: the sunbeams sway, the surface glints, bubbles rise from the diver.
Manic Miner: ENTER to play; Q E T U O left, W R Y I P right, bottom row jump, A-G pause,
H-ENTER music on/off, Shift + Space quit. Controller: stick moves, A or right trigger
jumps, START = ENTER, LT = music. F4: a picture for each of the twenty caverns, on its own
platforms, with fireflies, glowing crystals and dripping water; the score on an iron plate.
Jet Set Willy: ENTER to play; Q E T U O left, W R Y I P right, bottom row jump, A-G pause,
H-ENTER music on/off, Shift + Space quit. Controller: stick moves, A or right trigger
jumps, START = ENTER, LT = music. F4: the mansion by night, a picture for almost every room on its
own floors and stairs: dust in the light, drops, glints on the water, birds outside; the score on wood.
Alien 8: 0 starts; the menu starts on Kempston with directional control: the stick or the
arrows move the robot that way (up = up-right on the screen), A, right trigger or right
Ctrl jump, B or M picks up or drops, START = start game, LT or Space pause. 1 in the menu
for the keyboard: Z C B M turn left, X V N Symbol Shift turn right, row A-L forward, row
Q-P jump, 1-0 pick up or drop. F3: the robot in its own colour. F4: the ship's walls and floor in
each room's colour, lights that blink, vents that puff steam. F7: the tunes on a synth.
Hungry Horace: any key starts; Q up, Z down, I left, P right. Controller: stick or D-pad.
Horace Goes Skiing: any key starts; Q up, Z down, I left, P right (on the slope I and P
go across); S pause, a bottom-row key goes on; G with H: new game. Controller: stick or
D-pad, LT = pause.
Horace and the Spiders: any key starts; Q up, Z down, I left, P right, or a Sinclair
joystick; S pause. Controller: stick or D-pad, LT = pause. F4: a storybook picture behind
each level: tall mountains over a meadow that follows the ground's steps (the game's lines
hidden), the gorge painted on its cliffs at each round's height with a beam under the
spiders' bar, birds in the skies, a cave with rock shelves under the webs. F7: its notes on a
synth.
Ant Attack: G girl, B boy; V walk, Symbol Shift (left Ctrl) and M turn, C jump, S D F G
throw a grenade (S short, G far), SPACE ENTER P 0 the four points of view. Controller:
up walks, left/right turn, A or right trigger jump, X B Y grenades (short to far),
LB RB two points of view, Y = girl and START = boy at the start; with LT held X the fourth
throw, LB RB the other points of view. Enhanced: the walls in old stone on the desert's sand.
Knight Lore: 0 starts; the menu starts on Kempston with directional control: the stick or
the arrows move Sabreman that way, A, right trigger or right Ctrl jump, B or M picks up
or drops, START = start game. 1 in the menu for the keyboard: Z C B M turn left, X V N
Symbol Shift turn right, row A-L forward, row Q-P jump, 1-0 pick up or drop. F3: Sabreman in white.
F4: the castle's walls and floors, a wood round the rooms with trees, torches that light the wall round them, water that drips, eyes in
the dark of the doors. F7: the tunes on a synth.
Pentagram: 0 starts; the menu starts on Kempston: stick up or the up arrow walks, left/right
turn, down or X jumps, A, right trigger or right Ctrl cast a spell, B or M picks up or drops,
START = start game. 1 in the menu for the keyboard: Z C B M turn left, X V N Symbol Shift
turn right, row A-L forward, Q E T U O jump, W R Y I P cast a spell, 1-0 pick up or drop.
F3: Sabreman in white. F4: a forest by night (fireflies, eyes among the trees, stars) or old ruins whose
runes light up. F7: the tunes on a synth.
Head over Heels: any key moves the menu cursor, ENTER selects (the joystick menu starts on
Kempston). Jump 0 Space Symbol Shift M N B, carry ENTER L K J, fire Shift Z X C V, swop
S D F G. Controller: stick moves, A or right trigger jump, B carry, X fire, Y swop,
START = ENTER. F3: Head in white, Heels in yellow. F4: walls for each of the eight worlds above the
game's own: banners and torches, the market's lanterns, Egypt's braziers, the penitentiary's candles, a
moon base's lights and steam, shelves of books, a jungle, a dungeon.
Atic Atac: 4 knight, 5 wizard, 6 serf, 0 starts; the menu starts on Kempston. Keys (1 in
the menu): Q left, W right, E down, R up, T fire; Symbol Shift picks up or drops, Space
pauses. Controller: stick moves, A or right trigger fire, B picks up, LT pauses; on the menu LB
knight, X wizard, Y serf.
F3: each creature and item in its own colour. F4: stone, wood and rock in the rooms, the
scroll as parchment on a dark oak table, the rooms' lines darker, a garden when you escape; torches
and candles on the walls, drops in the caves, fireflies in the garden.
Lunar Jetman: 6 starts; the menu starts on Kempston. Keys (3 in the menu): X V N left,
C B M right, row A-L fire, row Q-P thrust; Z or Symbol Shift picks up, Caps Shift or Space
the other action, O pauses. Controller: stick moves (up thrusts), A or right trigger fire,
B picks up, X the other action, LT pauses. F3: Jetman, aliens and objects each in their
own colour, the rover white and cyan. F4: the Earth over the moon's night: stars twinkle, a
satellite passes, and now and then a meteorite falls onto the plain with a flash.
Pssst: 1/2 players, 3 keyboard, 4 Kempston joystick, 5 start; the menu starts on Kempston.
Keys: Q left, W right, E down, R up, T spray; hold Caps Shift to pause. Controller: stick
moves, A or right trigger sprays, START = 5, LT (held) pauses. F3: Robbie, the bugs and
the spray clouds each in their own colour. F7: the jingles (a flower grown) on a synth.
Bruce Lee: A one or two players, B computer or player opponent, C the controls (Kempston,
Protek, keyboard, Interface 2), ENTER begins; the menu starts on Kempston. Keys: Q up, A down,
O left, P right, Z to M punch or kick; ENTER pauses, Symbol Shift sound on or off, Caps Shift +
Space restarts. Controller: stick moves, A or right trigger punches or kicks, START = ENTER
(begins, pauses). F3: Bruce, the Ninja and the Yamo each in their own colour, the room in its own.
F4: ink-wash mountains above the temple's walls outside; each room its own picture on its
drawing (lacquered wood, framed ink paintings between the white posts, rice-paper screens, dug
earth with red tapestries, a pagoda in the clouds), a golden ring behind the wizard; birds
cross the sky outside, and each lantern glows until Bruce takes it; the scores on a strip of
rice paper, the floors' bricks in terracotta.
F7: the tunes on a synth.
Sabre Wulf: 1/2 players, 3 keyboard, 4 Kempston joystick, 5 cursor, 6 Interface II, 0 start;
the menu starts on Kempston. Keys: Q left, W right, E down, R up, T sabre; Space or Caps Shift
pauses. Controller: stick moves, A or right trigger swings the sabre, START = 0, LT pauses.
F3: Sabreman and the creatures each in their own colour. F4: the jungle's night, with fireflies and
eyes that open in the dark; the scores on bare earth. F7: the tunes on a synth.
The Trap Door: any key leaves the title; on the controls menu C continues (it starts on
J joystick: Kempston; K keys, R redefine), then L Learner Berk or S Super Berk. Keys: Z left,
X right, Q up, A down, C pick up or drop, T tip, H hold (pause). Controller: stick walks,
A or right trigger picks up or drops, B tips, LT holds, START = C, X = L, Y = S. F3: no solid blocks of
colour where Berk or Drutt walks over the trap door. Enhanced: the rooms' walls and floors painted in
stone. F7: the title tune on a synth.
Skool Daze: any key leaves the demo, then N (Y to give the cast your own names: C changes the one shown,
ENTER goes to the next). Q up,
A down, O left, P right; S sit, H hit, J jump, F fire the catapult, W write on a blackboard.
Controller (the game's own Kempston code, switched on): stick walks, A or right trigger
fires, B hits, X jumps, Y sits, LB writes (on the keyboard on the screen), START = N. F7: the
tune on a synth.
Back to Skool: during the countdown any key, then N keyboard, C cursor, K Kempston or I
Interface 2, then the cast (C changes the name shown, ENTER goes to the next). Q up, A down, O left,
P right (Caps Shift: fast); S sit, H hit, J jump, F fire
the catapult, W write, K kiss, M mount the bike, C catch a mouse or the frog, R release mice,
D drop a stinkbomb, G fire the water pistol, T throw it away. Controller (choose K): stick
walks, A or right trigger fires, B hits, X jumps, Y sits, LB writes, RB mounts the bike,
START = K, and at the cast's names START goes straight to the game; with LT held A fires the water pistol, B drops a stinkbomb, X catches, Y releases the
mice, RB throws the pistol away. F4: a spring sky behind the playground and the windows, a
flock of birds now and then. F7: the tunes on a synth.
Underwurlde: 1 keyboard, 2 Kempston joystick, 3 cursor, 4 Interface II, 0 start; the menu starts
on Kempston. Keys: Q left, W right, R up and jump, E down, T weapon; Caps Shift, Z, X, C or V
let go of the rope; Space, Symbol Shift, M, N or B pick up or drop a weapon; ENTER pauses.
Controller: stick moves (up climbs and jumps), A or right trigger uses the weapon, B lets go of
the rope, X picks up or drops, START = 0, LT pauses. F3: Sabreman, the creatures and the weapons
each in their own colour (the furniture keeps the room's). F4: eight zones on the way down, from
the castle's chapel to the basalt at the bottom: torches, dripping water, crystals that glow; the scores
on grey stone.
The Way of the Exploding Fist: in the demo 1 one player (or Kempston fire), 2 two players,
0 controls (keyboard, Sinclair or Kempston joystick, your own keys) and sound on or off. Player 1:
the keys round S (W up, E, D right, C, X down, Z, A left, Q), and 1 with them for the other moves;
player 2: the keys round J (U up, I, K right, M, N down, B, H left, Y) and Space. G and H together
go back to the demo. Controller (player 1's keys): the stick presses W, X, A and D (a diagonal
two of them), A or right trigger presses 1, START = 1. F4: a dawn sky and beaten earth in the two
scenes outdoors, a flock of birds now and then. F7: the tune before each bout on a synth.
Batman: first the joystick (it starts on Kempston; keys, or Fuller), then the menu: any key moves the
cursor, ENTER selects. Keys: Q A O P move, 0, Symbol Shift, M, N or B jump, Shift, Z, X, C or V carry,
Space both; 1 pauses (then Shift ends the game, any other key goes on). Controller: stick moves, A or
right trigger jumps, B carries, START = ENTER, LT pauses (Y then ends the game). F3: Batman and the
creatures in their own colours. F4: a panel under the equipment. F7: Beeper, Synth or AY (the 128K's
music). Stereo: the sounds from where they happen. Rumble: a life lost.
Movie: on the menu O the options (C changes one, any other key goes on), any other key starts. The
stick walks; fire goes to the signs below, then does the one chosen; down goes back to walking. Keys:
left Caps Shift, X, V, N or Symbol Shift, right Z, C, B, M or Space, up Q-P, down A-Enter, fire 1-0. The
balloon sign: type what he says, then ENTER (with the controller the keyboard on the screen opens by
itself). H stops the game; A, twice, gives it up. Controller: stick walks, A or right trigger is fire,
START = ENTER, Y = O, X = C. F3: the detective in white, the rest in the room's colour. F4: a night street
by a lamp on the menu, floors in the rooms. Stereo: the sounds from where they happen. Rumble: a punch, a
shot, a life lost.
Cookie: 1/2 players, 3 keyboard, 4 Kempston joystick, 5 cursor, 0 start; the menu starts on Kempston.
Keys: Q left, W right, E down, R up, T throw flour; hold Caps Shift to pause. Controller: stick moves
Charlie, A or right trigger throws flour, START = 0, LT (held) pauses. F3: Charlie, the ingredients
and the nasties each in their own colour.
Firelord: 1 Kempston joystick (chosen), 2 cursor, 3 Interface II, 4 keyboard (Q up, A down, O left,
P right, M fire), 5 define your own keys (pause, fire, up, down, right, left), 0 start. Controller:
stick moves the knight, A or right trigger fires, START = 0. F3: the knight, the spirits and the
sparks each in their own colour. F7: the tunes on a synth.
Mikie: any key leaves the hearts; 1 keyboard, 2 Kempston joystick, 3 cursor, 4 Interface II,
5 redefine keys. Keys: Q up, A down, O left, P right, M shout, N throw. Controller: stick moves
Mikie, A or right trigger shouts, with a direction it throws, START = 2 (Kempston). F3: Mikie and
the teachers stay black over the hearts, the doors and the walls. F7: the tunes on a synth.
The Great Escape: the menu starts on 2 Kempston joystick (1 keyboard: you define the keys, 3 Sinclair,
4 Protek), 0 starts; Break or Caps Shift + Space starts a new game. Controller: stick moves, A or
right trigger is fire: with up it picks up, with down it drops, with left or right it uses the first
or the second item; START = 0. F4: a hut's boards and the camp's earth round the picture. F7: the menu's march on a synth.
Frankie Goes to Hollywood: the menu starts on 3 Kempston joystick (1 keyboard: you choose left,
right, up, down and fire, then 1 to confirm; 2 AGF or Protek, 4 Interface 2), 0 starts.
Controller: stick moves Frankie, A or right trigger is fire, START = 0. F3: Frankie and the other
characters keep their own colour in front of the furniture. F7: the menu's tune on a synth.
Zombie Zombie: a control starts; on the menu E girl, R boy, T demo, Q joystick (K Kempston, S
Sinclair, P Protek or cursor keys, the default). Keys: 5 6 7 8 move, 0 or the bottom row fire.
Controller: stick or D-pad moves, A or right trigger is fire, START = 0; on the menu X girl, Y boy.
F3: the zombies, the player and the helicopter keep their own colour in front of the buildings.
Enhanced: the city's walls in old stone on the desert's sand. F7: the tunes on a synth.
Pyjamarama: any key leaves the title; on the menu 1 Sinclair joystick (6 7 0), 2 Kempston,
3 define keys, ENTER starts. Keys: O left, P right, M jump; Caps Shift + Space goes back to the
title. Controller: stick or D-pad walks, up, A or right trigger jumps, START = ENTER; it follows the
keys or the joystick chosen on the menu. F3: Wally stays yellow and whole in front of the things he
walks past, which keep their colours. F4: wallpapers behind the rooms, flames on the candles, the town
by night round the roof, space with its stars; the top of the screen on wood. F7: the title's tune on a
synth.
IK+: any key leaves the credits; then PLAYER 1 and PLAYER 2 PRESS FIRE NOW: the fire you press
picks your controls (F keyboard, 0 or 5 Interface 2, Kempston), N for no second player. Keys:
E R T, D G, X C V the eight directions round F, F fire. Controller: stick moves, A or right
trigger is fire (press it at PRESS FIRE NOW), START = Space (credits), B = N. F4: sand on
the beach.
Saboteur!: any key leaves the reward screen; on the menu J Kempston, K keyboard, P Protek,
R redefine keys, S start, then the skill level (1-9). Keyboard: A up, Z down, N left, M right,
Space fire; Caps Shift + Space aborts the mission. Controller (the menu starts on Kempston):
stick moves, A or right trigger fires (also starts from the menu), START = S, then X, Y or B
for skill level 1, 5 or 9. F3: the characters stay black on the coloured water and pier.
F4: a starry night over the sea: a lighthouse turns beyond the horizon, a ship and a
helicopter go by. F7: the menu's tune on a synth.
Saboteur II: any key leaves the reward screen; on the menu K keyboard, P Protek, J Kempston,
R redefine keys, M a mission code, S start. Keys as Saboteur!'s. Controller (the menu starts
on Kempston): stick moves, A or right trigger fires; on the menu left and right choose and A
picks (start, a mission code, the controls), or START = S. F3: the background keeps
its colours around Nina (the original blacks out every cell she is in). F4: a starry night
over the base, searchlights sweeping the sky from the watchtowers, red lamps blinking on the
dishes, a helicopter on patrol; grey rock in the tunnels. F7: the title tune on a synth, with
real drums.
Daley Thompson's Decathlon, day 1 and day 2 (two games, the two programs of the tape): on the menu
1 keyboard, 2 Kempston joystick, 3 Protek, 4 Sinclair, 5 demo; with the keyboard REDEFINE KEYS
Y or N; then your name: M and N go round the letters, Symbol Shift picks one. Keys: N left foot
and M right foot in turn to run, Symbol Shift jumps or throws. Controller: START = 2 (Kempston),
left and right go round your name's letters and A picks one, then left and right in turn to run,
A or right trigger jumps or throws. F4: the stadium's grass, track and sky. F7: the tunes (before each
event, at the end of the day) on a synth.
Monty on the Run: on the menu up and down move the star, jump picks it: 1 the Freedom Kit (choose
five things), 2 high scores, 3 play; or press 1, 2 or 3. Q W left and right, row Y-P up, row H-Enter
down, row Space-B jump; 6 7 8 9 0 too (Sinclair joystick). Controller: stick moves, A or right
trigger jumps, START plays. F3: Monty and the creatures in their own colours, behind the platforms
and the ladders as in the original. F4: a picture behind each area (the house, the tunnel, the sewers,
the stars, the tree stump, the road, the harbour, the hall), with drops, dust, stars and the
harbour's lighthouse. F7: the menu's tune on a synth.
Chuckie Egg: S starts (once the title's text scrolls), then 1-4 players; R redefines the keys, I
instructions. Keys: 2 up, W down, 9 left, 0 right, Z or M jump; Caps Shift + H pauses (S goes on),
Caps Shift + A back to the title. Controller: stick or D-pad moves, A or right trigger jumps, START
= S, Y = one player, LT pauses (START goes on). F3: Harry and the hens in their own colours, in
front of the ladders. F4: eight interiors (a barn, a stable, a hen house, inside the windmill, a hay
loft, a granary, a kitchen, a boathouse); through their windows it is day for the first eight
levels, then dusk, then night. F7: the opening tune and the one when Harry dies on a synth.
Cyclone: the menu starts on 4 Kempston (1 information, 2 keyboard, 3 Interface II, 5 Protek/AGF),
6 starts. Keys: 1 up, Q down, O left, P right, X forward, N change the view, M the map.
Controller: stick turns, climbs and dives, A or right trigger flies forward, B changes the view,
X the map, START = 6. F4: a painted sea with moving waves under the islands.

Elite: Y loads a commander, any other key starts a new one (Jameson); then SPACE plays on the
keyboard, fire or the stick left on the controller. Keys: N/M roll, S/X dive and climb,
SPACE/Symbol Shift (left Ctrl) faster/slower, A laser, T target and F fire a missile, U unarm
it, E E.C.M., W energy bomb, Q escape capsule, C docking computer, 1-4 the views (docked: 1
launch, 2 buy, 3 sell, 4 equip), H hyperspace (G and H together: to the next galaxy), J torus jump,
I/O the charts, D distance, B home the cursor, P data on a system, K market, L status, ENTER
inventory, R find a planet. Caps Shift pauses (SPACE goes on; R, D, K, Y, B, Q, S are the
options then). Symbol Shift when docked saves or loads the commander: to "Elite.tap" next to
the game, a tape file emulators open too. Controller: stick rolls, dives and climbs, A or right
trigger fires the laser, X fires a missile, Y targets it, B E.C.M., RB faster, LB slower,
START = ENTER, right stick up the market prices, down pause; with LT held, D-pad 1-4 (up
launches), A hyperspace, B docking computer, X torus jump, Y status, LB and RB the charts (the
stick moves the cursor), START data on the system, RT distance, left stick click cursor home,
right stick click find a planet, right stick up energy bomb, down escape capsule, left unarm,
right galactic jump. Amounts are chosen at the top of the screen: left and right, A types, X goes
on, BACK leaves. F4: space behind the 3D view, turning and sliding with the ship.

R-Type: fire (0, or A) skips the credits at the start; any key goes on at "REWIND SIDE 2" and "STOP
TAPE" (the levels then load at once). The fire that starts a game picks the controls: 0 the keys 6 7
8 9 0 (left, right, down, up, fire), 5 the keys 1-5, a Kempston joystick's, or the keys chosen with
ENTER on the menu. Hold fire to charge the beam; SPACE sends the Force off or calls it back. Caps
Shift + 1 pauses, Caps Shift + 2 goes on. Controller: stick or D-pad moves, A or right trigger fires
(hold it to charge), B the Force, LT pauses, START goes on. F4: a biomechanical scene for each of
the eight levels, sliding slowly behind the game's. Stereo: the shots, hits and explosions from
where they happen (the game has no music). Rumble: the ship destroyed, a fully charged beam.
Dizzy: SPACE starts; Z X left and right, SPACE jumps, ENTER picks up, drops or uses; P pauses (P
again goes on), Q goes back to the title. Also the keys 5 8 7 0, or a Kempston joystick after K on
the title. Controller: stick or D-pad moves, A jumps (and starts), B picks up, drops or uses, LT
pauses. F3: Dizzy and the things each in their own colour, Dizzy whole in front of what he walks
past. F4: Katmandu by night in eight zones (the forest and the village, the graveyard, the mountain,
the caves, the mine, the crypt, Zaks's castle), with stars, lanterns and torches. F7: the title tune
on a synth. Stereo: the steps and the things from where they happen, the tune's two voices apart.
Rumble: a life lost.
Treasure Island Dizzy: the key that starts the game picks the controls: ENTER the keys Z X (left,
right), SPACE (jump), ENTER (pick up, drop or use); 0 the keys 6 7, 9, 0 (the controller presses
them); K a Kempston joystick. Controller: stick or D-pad moves, A jumps, B picks up, drops or uses,
and B starts. F3: Dizzy keeps his white in front of the palms and the rocks, the things their own
colours. F4: the island by day (the beach, the sea bed, the village, the tree houses, the pirates'
caves), with gulls, sunbeams under the sea and torches. F7: Beeper, Synth (the title tune) or AY
(the 128K's music). Stereo: the steps from where Dizzy is, the title tune's voices apart, the AY's
channels. Rumble: a life lost.
Fantasy World Dizzy: SPACE or fire starts and picks the controls: SPACE the keys Z X (left, right),
SPACE (jump), ENTER (pick up, drop or use); 0 the keys 6 7, 9, 0 (the controller presses them); a
Kempston's fire the Kempston. Controller: stick or D-pad moves, A jumps, B picks up, drops or uses,
and B starts. F3: Dizzy and the things each in their own colour. F4: the kingdom by day, a
picture for each zone (the dungeon, the castle, the tree houses, the market, the volcano..., upside down
at the bottom of the well), with torches, birds and glints on the water. F7: Beeper or AY
(the 128K's music; the 48K has no tune). Stereo: the AY's channels. Rumble: a life lost.
Tornado Low Level: any key on the title, then the menu: 1 keyboard, 2 Interface II, 3 starts, 4
instructions (it starts on a Kempston joystick). Keys: 1 up, Q down, G left, H right, X takes off
and sweeps the wings, M the map, Z and P together abort the mission. Controller: stick forward
dives, back climbs, left/right turn, A takes off and sweeps the wings, X the map, START = 3; it goes on
working after 1 or 2 on the menu.
F4: painted water with moving waves under the landscape (the sea, the rivers and the lakes).
Rumble: a Tornado lost, a target destroyed.
Trashman: 1 keyboard (cursor keys 5 6 7 8, 0 fire), 2 Kempston joystick, 3 Interface 2, 4 cursor
joystick; then the name: up and down choose a letter, fire takes it (SPACE goes back to the menu),
and one player or two. Walk into a bin to lift it, to the back of the lorry to empty it, and back to
its house; fire answers who calls you in. Controller: START = 2, the stick walks and chooses the
letters, A or right trigger fire, LT back to the menu. F3: the trashman, the dog and the bike white
in front of the hedges, the houses and the lorry. F4: the road's asphalt. Stereo: the sounds from
where he is. Rumble: run over, bitten by the dog, hit by the bike, out of time.
Travel with Trashman: 1 your own keys, 2 Kempston joystick, 3 Interface 2, 4 cursor keys (5 6 7 8, 0
fire); the name as in Trashman. Up and down choose a flight or the job offered, fire takes it; SPACE
goes back to the menu. Controller: START = 2, the stick walks and chooses, A or right trigger fire,
LT back to the menu. F3: the people each in their own colour. F4: the ground of each of the thirteen
cities (the bullring's sand, the lagoon of Samoa, a wet street of Hong Kong...) and the map's sea,
which glitters, as do Samoa's lagoon (with its gulls) and Benares's river, and Hong Kong's neon
lights on the ground. F7: the tune on a synth. Stereo: the sounds from where he is. Rumble: the
bull, the police in Moscow.
Tir Na Nog: 1 enters the Land of Youth. Keys: Z C B M left, X V N Symbol Shift right; A D G J L turn the view
right, S F H K ENTER left; Caps Shift, Space, 0 or 1 thrust; Q E T U O pick up, W R Y I P drop, 2 3 7 8 9
choose what to use; 5 stops the game, 4 lets it play by itself, 6 goes back to the menu. Controller: stick
left/right walks, up/down (or RB/LB) turns the view, A or right trigger thrusts, X picks up, B drops, Y the
next thing carried, START = 1, LT pauses. Enhanced: the paths, the forests, the caves and the castle
painted; drops fall in the caves. Rumble: a plant's bite, a ghost, a stone face.
Gunfright: 1 players, 2 controls, 3 starts; the menu starts on Kempston, the sheriff goes the way of the stick.
Keys: X V B M left, C N right, row A-ENTER forward, Q-P or 1-0 shoot, Z or Symbol Shift the town from the
other side, Caps Shift or Space pause. Controller: stick moves (in a duel, the sight), A or right trigger
shoots, B the town from the other side, X one or two players, START = 3, LT pauses. Enhanced: the houses, the
ground and the duels painted; dust in the wind and behind the horses. F7: the tunes on a synth. Stereo: the
sounds from where they happen. Rumble: a life lost, his shots in the duel.
Booty: 1 keyboard, 2 Interface II, 3 cursor, 4 Kempston, 5 your own keys, 0 starts, M music; the menu starts on
Kempston. Keys: 5 left, 8 right, 7 up, 6 down, A opens a door; P, held, pauses (keyboard only). Controller:
stick moves, A or right trigger opens a door and takes its key, START = 0. F3: the boy and the pirates in
their own colours. F4: a picture for each of the twenty holds: drops from the beams, rats' eyes in the dark, the
sea's light in the portholes. F7: the tune on a synth. Stereo: the sounds from where they happen. Rumble: a
life lost, a bomb, the sea coming in.
Bugaboo (The Flea): G starts, A abandons. 1 jumps left, 0 jumps right: the longer you hold it, the further the
jump. 5 8 6 7 scroll left, right, down and up. Controller: stick or D-pad left/right jumps, up/down scrolls,
LB/RB scroll left and right, Y abandons, START = G. F4: the cavern's far walls, with drops that fall from the
ledges, and Cebolla's stars. In Enhanced the view glides. F7: the tunes and the beeps on a synth. Stereo: the
sounds from where the flea is. Rumble: the dragon, a knock against the rock.
Short Circuit: two parts in one game: the first ends at the door EXIT and goes on to the second. 0 starts, 6
starts part 2 on its own, 1 keyboard, 2 Kempston (chosen), 3 cursor, 4 Interface II, 5 your own keys. Keys: N
left, M right, S up, X down, A fire; Symbol Shift + Q gives up. Part 1: fire lights the next program, or uses
it on what is in front; 1 2 3 and Y N answer. Part 2: up jumps, down ducks, fire shoots the laser, H held
pauses. Controller: stick moves, A or right trigger fires, B jumps, START = 0, X = 6, LT pauses (A goes on),
right stick down gives up. Enhanced: the rooms and the fields painted, screens and lamps alight, birds far
away. F7: Beeper, Synth or AY. Stereo: part 2's sounds from where they happen. Rumble: a blow, the end.
Hyper Sports: 1 keyboard, 2 Kempston, 3 cursor, 4 Interface II, 5 your own keys; then your name: left and right go
round the letters, fire picks one, r rubs out, e ends. Keys: O left, P right, Q fire. Left and right in turn to
run, swim and lift; fire jumps, breathes, shoots the arrow; in the skeet left and right fire the two guns.
Controller: stick or D-pad, or X and B for left and right; A or right trigger fires, START = 2. Enhanced: the
pool, the stadium and the hall painted, with glints on the water, clouds that go by and the
photographers' flashes. F7: the tunes on a synth. Stereo: the two guns. Rumble: a foul, a false start,
the game over.

Requirements: Windows 10 or 11, 64-bit. OpenGL 2 for shaders (without it the game still
runs, without shaders).

Licence
-------
ZX Recomp is free software under the GNU General Public License version 3 (LICENSE.txt).

Included software and licences
------------------------------
- SkoolKit 10.2 by Richard Dymond (GPL-3.0-or-later), inside ZX Recomp.exe: loads tapes.
  Licence: licences\SkoolKit-GPL-3.0.txt - source:
  https://github.com/skoolkid/skoolkit/archive/refs/tags/10.2.tar.gz (also https://skoolkit.ca)
- Python (PSF licence), inside ZX Recomp.exe. Licence: licences\Python-PSF.txt
- Pillow 13.0 by Jeffrey A. Clark and contributors (MIT-CMU), inside ZX Recomp.exe: the
  launcher's pictures. Licence, with those of the libraries it includes:
  licences\Pillow-MIT-CMU.txt
- Qt 6.12.1 and PySide6 6.12.1 by The Qt Company and contributors (LGPL-3.0), inside
  ZX Recomp.exe, unmodified: the launcher's window. Licence: licences\Qt-PySide6-LGPL-3.0.txt
  (with the GPL-3.0 in LICENSE.txt), details in licences\Qt-PySide6.txt - source:
  https://download.qt.io/official_releases/QtForPython/pyside6/ and
  https://download.qt.io/official_releases/qt/6.12/6.12.1/
- FFmpeg 7.1.1 (LGPL-2.1-or-later), in zxvideo.dll inside ZX Recomp.exe: plays a gamelist's
  videos (MP4 with H.264, AAC or MP3 only). Licence: licences\FFmpeg-LGPL-2.1.txt, details in
  licences\FFmpeg.txt - source: https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz
- TinyCC 0.9.27 (LGPL-2.1), inside ZX Recomp.exe: compiles the games.
  Licence: licences\TinyCC-LGPL-2.1.txt - source:
  https://download.savannah.gnu.org/releases/tinycc/tcc-0.9.27.tar.bz2
  (its libtcc.dll built again from that source with llvm-mingw, unchanged, so that an error in
  a game's C code is reported instead of closing the launcher)
- SDL 3.4 (zlib), SDL3.dll (inside ZX Recomp.exe, copied once into the Games folder),
  unmodified: the games' window, sound, keyboard and controllers, and the launcher's controller and its videos' sound.
  Licence: licences\SDL3-zlib.txt - source: https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22
- librashader 0.12.0 (MPL-2.0), librashader.dll (inside ZX Recomp.exe, copied once into the
  Games folder), unmodified: runs .slangp shader presets.
  Licence: licences\librashader-MPL-2.0.txt - source:
  https://github.com/SnowflakePowered/librashader/tree/librashader-v0.12.0
- Recipes (inside ZX Recomp.exe): the instruction addresses in the recipes of Scuba Dive,
  Manic Miner, Jet Set Willy, Skool Daze and Back to Skool come from disassemblies made with
  SkoolKit: Scuba Dive by nzeemin (https://github.com/nzeemin/skoolkit-game-revs), Manic Miner,
  Jet Set Willy, Skool Daze and Back to Skool by Richard Dymond
  (https://github.com/skoolkid/manicminer, https://github.com/skoolkid/jetsetwilly,
  https://github.com/skoolkid/skooldaze and https://github.com/skoolkid/backtoskool,
  CC BY-SA 3.0); Elite's from Rasmus M's (https://github.com/Rasmus-M/elite-skoolkit).
- Shaders (Scanlines, CRT Light, CRT TV, CRT Guest Advanced, CRT Royale, Smooth): presets
  from libretro/slang-shaders, licences in each file (GPL-2.0-or-later, MIT, public domain).
  Source: https://github.com/libretro/slang-shaders
