# Changelog

## 1.5.6

- TAKE goes only by the text in the game's search box. Another text at the same height (the gold amount in a narrow game window, the name of a hideout person behind the stash window) no longer hides the button and is never used as the search.
- An empty search box is called empty under "How it works", not "not readable". TAKE appears once you type something; the help no longer says that an empty box takes the whole tab.
- The text report of Diagnostics says whether the search box was found, which texts lie in its row and how far from it, and whether the whole game UI was looked at. The list of UI texts starts with that row.

## 1.5.5

- Built with the plugin SDK headers of POEFixer 438. Nothing changes in what the plugin does.

## 1.5.4

- A run stops when you leave the area or the game, when the inventory closes and when POEFixer itself uses the mouse. Letting go of Ctrl or moving the mouse no longer makes it click a neighbouring slot.
- TAKE pressed right after a tab switch no longer clicks the places of the old tab.
- Long search texts no longer hide TAKE, and regular expressions work in every game language.
- TAKE's own search notices items you have crafted or replaced.
- "Mod text language" is now "Search text language" and can be changed at any time.
- A settings file that was locked at the start is not lost.

## 1.5.3

- Path of Exile 2 patch 1.0.1: the waystone totals (item rarity, pack size, monster rarity, monster effectiveness, waystone drop chance) are searched by their right names again. After the patch each value was found under another total's name.
- The item types the patch added have their item class, so a search for a class finds them.

## 1.5.2

- Path of Exile 2 1.0: the item classes are regenerated from the 1.0 game data (Tower Shields, Targes and Crest Shields replace Shields; Coins are new).
- Path of Exile 2 1.0: the waystone totals (item rarity, pack size, monster rarity, monster effectiveness, waystone drop chance) read the game's 1.0 stats.

## 1.5.1

- Built with the current plugin SDK headers (desktop 396: the Well of Souls offers; desktop 395: merchant tab listings and item granted skills). Nothing changes in what the plugin does.

## 1.5.0

- TAKE now takes exactly the items the game outlines: it reads the game's own result of the Highlight Items search, so item level, rarity, properties (Quality, Armour, Energy Shield...), requirements and the game's filters (`ilvl:80`, `tier:15`, `loc:3,5`) all work, in your game's language. New setting "Take exactly what the game outlines" (on by default); the "How it works" card shows whether the game's highlight or Quick Stash's own search decided.
- When the game's result cannot be read (for example right after a game patch), Quick Stash's own search is used. It now also finds the rarity, item level, waystone tier and level requirement lines (`Rarity: Rare`, `Item Level: 82`, `Requires: Level 80`), `unidentified`, `ilvl:80` and `tier:15`, and checks each search word line by line like the game.
- The Diagnostics report shows, for every item, the game's own highlight state and search text next to Quick Stash's.

## 1.4.9

- TAKE also finds items by their class, as the game's search does: it matches the "Item Class: Helmets" line of the item's text, so "helm" takes every helmet (an Ancestral Tiara too) and "jewel" every jewel, in English and in the mod text language (Automatic: the game language). The class names come from the game's own data.
- The Diagnostics report lists each item's class line.

## 1.4.8

- Built with the current plugin SDK: a controller that is not XInput reports no port (-1) even when ready.

## 1.4.7

- Follows the program language (ten languages).
- "Automatic" mod text language takes the game language POEFixer knows (POEFixer 371 and later); an older POEFixer still reads it from the search box label.
- TAKE also finds the search box by the game's own label in the game language, so clients whose label the plugin did not know work too.
- In a non-English game the search also finds the game's own word for Corrupted and the waystone reward lines (Item Rarity, Monster Pack Size and the others).

## 1.4.6

- Works with the separate menu window (POEFixer 366): the host hands the plugin the right drawing context for its settings tab and for its overlay.
- The diagnostics capture records the game's screen size, not the size of a separate menu window.

## 1.4.5

- Rebuilt with the updated plugin SDK headers (POEFixer 365 adds optional calls for UI control names, stash objects and tabs, wider entity scans and the host automation flag). No change in what the plugin does.

## 1.4.4

- The "?" next to a section title now sits in its own gap instead of on the section's line.
- Diagnostics now looks the same as in the other POEFixer plugins.
- The transfer section has a shorter title, so its "?" stays visible in a narrow window at a large font size; the status lines under "How it works" wrap instead of running off the card.

## 1.4.3

- First POEFixer release: runs smoothly even with full stash tabs; item reading moved off the game frame.
- TAKE search now works like the game's: several words, "quoted phrases", !exclusions, a|b and regular expressions.
- Searching in Russian, Korean, Chinese and other languages ignores capital letters correctly; mods can be searched in your client's language.
- TAKE waits until all items are read, stops when you open another stash tab or your backpack is full, and no longer matches hidden mod ids.
- A run stops when the POEFixer menu opens; alt-tab no longer moves your cursor in another program.
- Redesigned settings (exclusion map you can drag across, live status, Diagnostics with a copyable report) and crisper in-game buttons that scale with the game.
- Settings are saved safely and only when changed; a damaged or locked settings file is kept (copied to settings.json.corrupt) instead of being replaced by the defaults.

## 1.4.2-beta.2 and earlier

See the original project: https://github.com/omrfarukarpa/poefixer-quickstash
