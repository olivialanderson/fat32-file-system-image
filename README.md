# FAT32 File System

COP4610 Project 3. This project is a user-space, shell-like utility, written in C, that mounts
a FAT32 image file and runs commands against it without corrupting it. It parses the boot
sector, follows cluster chains through the FAT, and reads and writes directory entries directly
in the image.

## Group Members

- **Olivia Anderson**
- **Gabriel Valladares-Ruiz**
- **Gannon Wooley**

## Division of Labor

### Shared Infrastructure
- **Responsibilities**: Boot sector and directory entry structs, cluster/FAT helpers, the
  Makefile and repo layout, and the shell loop built on the provided lexer.
- **Assigned to**: Olivia Anderson, Gabriel Valladares-Ruiz, Gannon Wooley

### Part 1: Mounting the Image
- **Responsibilities**: Open the image from `argv[1]`, show the `[IMAGE]/[PATH]/>` prompt, and
  implement `info` and `exit`.
- **Assigned to**: Olivia Anderson

### Part 2: Navigation
- **Responsibilities**: Track the current working directory and implement `cd` and `ls`.
- **Assigned to**: Olivia Anderson

### Part 3: Create
- **Responsibilities**: Free-cluster allocation, adding directory entries, and `mkdir` and
  `creat`.
- **Assigned to**: Olivia Anderson

### Part 4: Read
- **Responsibilities**: The open-file table and `open`, `close`, `lsof`, `lseek`, and `read`.
- **Assigned to**: Gannon Wooley

### Part 5: Update
- **Responsibilities**: `write` (extending files as needed) and `mv`.
- **Assigned to**: Gannon Wooley

### Part 6: Delete
- **Responsibilities**: Freeing cluster chains and implementing `rm` and `rmdir`.
- **Assigned to**: Gabriel Valladares-Ruiz

## File Listing

```text
filesys/
├── include/
│   ├── create.h
│   ├── delete.h
│   ├── fat32.h
│   ├── lexer.h
│   ├── navigation.h
│   ├── read.h
│   └── update.h
├── src/
│   ├── create.c
│   ├── delete.c
│   ├── fat32.c
│   ├── lexer.c
│   ├── main.c
│   ├── navigation.c
│   ├── read.c
│   └── update.c
├── .gitignore
├── division_of_labor.md
├── Makefile
└── README.md
```

## How to Compile & Execute

### Requirements

- **Compiler**: `gcc` (C99)
- **Tools**: `make`
- **Image**: `fat32.img` from the course files, extracted into the repository root

### Compilation

```bash
make
```
This builds the executable at `bin/filesys`. Run `make clean` to remove `bin/` and `obj/`.

### Execution

```bash
./bin/filesys fat32.img
```
or

```bash
make run
```
The program prints a `fat32.img/>` prompt and accepts the commands below. The program exits
with an error if the image file does not exist.

## Commands

| Command | Status |
|---------|--------|
| `info` | Done |
| `exit` | Done |
| `ls` | Done |
| `cd [DIRNAME]` | Done |
| `mkdir [DIRNAME]` | Done |
| `creat [FILENAME]` | Done |
| `open [FILENAME] [FLAGS]` | Done |
| `close [FILENAME]` | Done |
| `lsof` | Done |
| `lseek [FILENAME] [OFFSET]` | Done |
| `read [FILENAME] [SIZE]` | Done |
| `write [FILENAME] "[STRING]"` | Done |
| `mv [SOURCE] [DEST]` | Done |
| `rm [FILENAME]` | Done |
| `rmdir [DIRNAME]` | Done |

## Shared Open-File Table Interface

Project 3 uses `OpenFileEntry open_files[10]` inside `FileSystem`. Each entry contains
`active`, `name`, `mode`, `offset`, `canonical path`, `first_cluster`, and `size`.
Gannon should use `find_open_file_slot()` to allocate an inactive entry and
`find_open_file_by_name()` or `find_open_file_by_path()` to find an active entry.
Set `active = 0` when closing a file. The table is initialized when the image is mounted.

Open-file paths must be canonical absolute FAT paths: uppercase 8.3 names, rooted at
`/`, and with no trailing slash (for example, `/DIR1/FILE.TXT` or `/A/B.TXT`).
Gannon should populate
the `path` field consistently for `open`, `close`, `lseek`, `read`, and `write`.
`open_file_is_open()` supports exact file checks used by `rm`.
`open_file_is_open_in_directory()` supports directory and nested-directory checks used
by `rmdir`. This interface should be used instead of creating a second open-file table.

## Development Log

Each member records their contributions here.

### Olivia Anderson

| Date       | Work Completed / Notes |
|------------|------------------------|
| 2026-11-18 | Set up the repo layout, Makefile, and `.gitignore`; added the provided lexer |
| 2026-11-18 | Implemented image mounting, the shell prompt, `info`, and `exit` |
| 2026-11-18 | Implemented `ls` (skips deleted, long-name, and volume label entries) |
| 2026-11-24 | Added the shared `find_entry` lookup and implemented `cd` (including `.` and `..`) |
| 2026-11-24 | Added FAT write helpers (allocation, FAT sync, new entries); `mkdir`, `creat` |

### Gabriel Valladares-Ruiz

| Date       | Work Completed / Notes |
|------------|------------------------|
| 2026-12-03 | Implemented shared open-file table infrastructure and lookup helpers, cluster-chain freeing, `rm`, and `rmdir` |

### Gannon Wooley

| Date       | Work Completed / Notes |
|------------|------------------------|
| 2026-12-03 | Implemented and tested open, close, lsof, lseek, and read using the shared open-file table |
| 2026-12-03 | Implemented and tested write and mv, including cluster allocation, directory moves, and quoted string handling |

## Known Limitations

- Commands use FAT32 short 8.3 filenames.
- Long filename creation and lookup are not supported. Moving,
  renaming, or deleting an entry removes its associated long-name records.
- Disk I/O failure recovery is not transactional.
- Corrupted FAT chains are not fully supported.


- The root directory has no `.` and `..` entries in FAT32, so `ls` at the root does not list
  them. Other directories list them from their stored entries.
- The Makefile does not track header dependencies. Run `make clean` before `make` after
  changing a file in `include/`.

## Considerations

- Run `make clean` before staging changes. Do not commit `bin/`, `obj/`, or the image file;
  `.gitignore` excludes them.
- Test against a fresh copy of `fat32.img` so a bad write can be undone by re-extracting it.
- AI use: Claude (Anthropic) helped with setup steps and the mounting, `info`, `exit`, `ls`, `cd`,
  `mkdir`, and `creat` code. The team reviewed and tested all output.

- AI use: ChatGPT assisted with implementing and testing the Part 4 Read and Part 5 Update commands.
