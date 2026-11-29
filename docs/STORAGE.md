# Storage & Files

Four simple, visual pages about files and disks. Everything is simulated in memory (`core/vfs.*`, one
`VirtualFs`); the real disk is never read or written, except a disk image file that you choose explicitly in
*File Management > More*.

| Page (module id) | What you do | Disk used |
|---|---|---|
| **File Management** (`storage.explorer`) | manage files and folders | the shared virtual disk |
| **File Permissions** (`storage.access`) | tick rwx bits and see who may access a file | the shared virtual disk |
| **File Allocation** (`storage.blocks`) | watch contiguous / linked / indexed allocation block by block | a separate demonstration disk |
| **File Recovery** (`storage.recovery`) | watch a deleted file being recovered (or not) | a separate simulation disk |

File Management and File Permissions work on the same shared disk, so a file created in one page appears in
the other, and permission changes immediately affect what the users may do in File Management. File Allocation
and File Recovery need a special, known disk state, so they use their own isolated copies; they never change
your files.

## 1. File Management

* **Left:** the user who performs the operations (alice, bob, carol, or root = administrator) and the folder tree.
* **Centre:** the files of the current folder as icons and seven buttons: **New File**, **New Folder**, **Open**,
  **Rename**, **Copy**, **Move**, **Delete**. Double-click a folder to enter it, or a file to open it. *More*
  holds *Reset to the sample files*, *Save disk image* and *Load disk image*.
* **Right:** properties of the selected item (name, type, size, location, permissions) and its content, which
  can be edited and saved.
* **Highlights:** new files and folders flash green (also in the folder tree), copies and moved items flash blue
  in their new place, a moved item fades out orange and a deleted item fades out red (struck out), a renamed item
  flashes yellow. Errors (for example *Permission denied* when bob writes into alice's private folder, or deleting
  a folder that is not empty) are shown in red under the list.
* Copying into the same folder creates `copy-of-<name>`. Names may not contain spaces or `/`.

## 2. File Permissions

* Choose a **File** (or folder) of the virtual disk.
* Tick the **3 x 3 matrix**: Owner / Group / Others x Read / Write / Execute. The **symbolic** (`rw-r-----`) and
  **octal** (`640`) forms update immediately. The bits are changed as the file's owner (an owner may always
  change them).
* **Check access as** the owner, a group member or another user. The page picks a representative user (for
  example carol for group *staff*, bob as "other") and shows **Read / Write / Execute: Allowed or Denied**.
* The row of the class that applies is highlighted. Exactly one class applies: owner first, then group, then
  others. If a result is denied although the bit is set, the explanation names the reason - usually a folder on
  the path that the user may not enter (search permission `x`), as for bob and `/shared/plan.txt`.
* Root is not used as a representative user, because the simplified root bypasses the bits.

## 3. File Allocation

* Choose the **Algorithm** (Contiguous, Linked or Indexed) and the **File size** (1-16 blocks), then **Run**.
* The demonstration disk has 32 blocks of 64 bytes: blocks 0-3 are metadata; files A, C, E, G and I are already
  stored; the free space is split into runs of 2, 3, 4 and 2 blocks (11 free, largest run 4).
* **Contiguous:** first fit - each free run is checked from the start of the disk; a run that is too short is
  rejected; the first run that is long enough is allocated. A file of 5 blocks fails although 11 blocks are free
  (external fragmentation).
* **Linked:** the lowest free blocks are taken one by one, wherever they are; then the next pointers are drawn
  (the last block has -1).
* **Indexed:** the first free block becomes the index block; then the data blocks are taken; then every index
  entry (logical block -> physical block) is drawn as an arrow.
* **Result panel:** required blocks, allocated blocks (data + index), free blocks, result.
* **Compare Algorithms** allocates the same file with all three algorithms and lists which ones fit.
* Playback: Run, Pause / Resume, Previous, Next, Reset, speed.

**How the steps are produced** (`core/fsanim.cpp`, `animateAllocation()`): the demonstration disk is built by
the engine (files created, then B, D, F, H deleted). The trace replays the engine's own search rule
(`VirtualFs::findFree`: first fit for contiguous, lowest free blocks for linked / indexed, index block first).
Then the engine really allocates the file, and the trace is checked against the blocks the engine chose
(`std::logic_error` otherwise). Pointer and index arrows come from the engine's `next` fields and `indexBlock`.

## 4. File Recovery

* Three scenarios (the buttons; the same three are the page's samples): **Fully Recoverable**, **Partially
  Recoverable**, **Unrecoverable**. Choose one and press **Run**.
* Animation: the original file `/home/alice/notes.txt` (150 bytes in 3 blocks of 64 bytes; the last block holds
  22 bytes) in blue -> deleted: blocks free but still holding the data (orange) -> a new file reuses none, one
  or all of the blocks (red) -> the recovery scan checks every block (green = intact, red = overwritten) ->
  result.
* **Result panel:** original file, original size, recoverable data, recovery percentage, status, and the
  recovered content (`?` = lost byte). **Restore to /recovered** writes the recovered bytes into a new file with
  a unique name on the simulation disk.
* Results: Fully Recoverable 150 of 150 bytes (100 %), Partially Recoverable 86 of 150 bytes (57 %),
  Unrecoverable 0 of 150 bytes (0 %). The percentage is computed from bytes, not from blocks: losing the first
  block (64 bytes) loses 43 % of the file, not one third.

**How the steps are produced** (`animateRecovery()`): `loadRecoveryPreset()` builds the scenario with the
engine on an isolated disk; the steps come from the deleted-inode record (original blocks and their
generations), the blocks whose generation changed (reused), and `VirtualFs::analyse()` (byte-exact).

## 5. Samples

| Page | Samples |
|---|---|
| File Management | Sample folders and files; Empty disk (both replace the shared disk; you are asked first) |
| File Permissions | Private file (600); Group file (660); File inside a private folder |
| File Allocation | Contiguous: first fit; Contiguous: not enough consecutive space; Linked allocation; Indexed allocation |
| File Recovery | the three scenario buttons themselves (no separate Load Sample button) |

`File > Open File...` still imports a virtual disk image (`.osvfs`) into the shared disk.

## 6. Kept in the engine (not shown in the simplified pages)

`core/vfs.*` still has hard and symbolic links, file descriptors and the open-file table, chown / chgrp,
signature carving, metadata loss, the block-allocation workload comparison (`compareAllocation`) and the five
recovery presets; they are covered by `tests/test_vfs.cpp`. The real file-syscall demo is still available as
`ossim_helper fsdemo` (tested by `test_native`), but no page starts it any more.

## 7. Tests

* `tests/test_fsanim.cpp` (156 checks): the demonstration disk pattern for all three algorithms; contiguous first
  fit (3 blocks -> 13-15, 4 -> 18-21) and failure (5 blocks: "largest run is 4"); linked blocks and pointers
  7->8->13->14->15; indexed index block 7 and its four entries; every size 1-16 for every algorithm agrees with
  the engine; recovery 100 % / partial / 0 % from bytes; colours of the final step; restore with unique names.
* `tests/test_vfs.cpp`: the engine itself (unchanged).
* GUI self-test (Storage section): the four tab names; New File / New Folder / Open / Save / Rename / Copy (also
  in the same folder) / Move / Delete with highlights; a non-empty folder cannot be deleted; bob cannot write into
  alice's folder; permission results for owner, group member and other user, octal and symbolic updates, folder
  traversal denial; the three allocation algorithms, the fragmentation failure, Compare Algorithms, repeated Run;
  the three recovery scenarios and restore; the shared disk is never changed by the animations.
