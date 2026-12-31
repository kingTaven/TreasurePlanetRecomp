# Level Select

Tick **"Level Select (pause menu)"** on the Mods page (Debug & Practice). In a level,
pause: **Level Select** is the last entry. It opens **Restart this level** and the game's
worlds; pick a world, then a level, and the game goes there at once, its intro movie
included - the same way the pause menu's own exit leaves a level.

The names and the grouping are the game's own (its language text: the level names by
slot at `0x800F0EFC`, and a list by world at `0x800F10E1`):

| World | Levels (slot) |
|---|---|
| Montressor | Montressor 1 (5), Montressor 2 (6), Montressor Race (15) |
| Spaceport | Spaceport 1 (7), Spaceport 2 (8), Scroop Boss (16), Spaceport Race (13) |
| The Legacy | The Legacy 1 (9), The Legacy 2 (10), Legacy Race (14) |
| Treasure Planet | Treasure Planet 1 (11), Treasure Planet 2 (12), Silver Boss (17), Treasure Planet Race (18) |
| Hub and extras | Hub (1), the attract demos of Montressor 1, Montressor Race and Montressor 2 (2-4, playable when picked here), Credits (19) |

A demo starts with a save of its own, made for the title screen. Picked here, yours is kept aside and comes
back at once, so nothing you find in a demo counts and nothing of yours is lost.

## Adding levels or groups

The list is data at the top of `src/mods/tp_levelsel.c`:

```c
static const tp_ls_level ls_spaceport[] = {
    { "Spaceport 1", 7 }, { "Spaceport 2", 8 }, { "Scroop Boss", 16 }, { "Spaceport Race", 13 },
};
static const tp_ls_group tp_ls_groups[] = {
    LS_GROUP("Montressor", ls_montressor),
    ...
};
```

A level is a label and the game's level slot (tp_game.h, TP_SLOT_*). A new group is one
more array and one more `LS_GROUP` line - custom levels will be a group of their own.
Limits from the pause menu's item pool: up to 9 groups (the first page also holds Restart),
up to 10 levels per group.

## How it works

`docs/RESEARCH.md` ("The pause menu") has the engine. In short: the entry uses the pause
page's never-used item 8; our pages are page objects in our own memory whose items
borrow the Options pages' pool items while they are shown (the game's items come back
as soon as the menu returns to its pages, or Start closes it); each level opens a
"warp page" of its own, and the moment the engine opens one the plugin closes the menu
and requests the level exit, all at the entry of the menu engine (`game.toml` hook
`0x8006BD40`).
