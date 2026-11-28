# Play History Export Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Export stored foobar/last.fm plays to ListenBrainz JSON or Libre.fm TSV from the preferences page.

**Architecture:** Pure, fb2k-independent logic (merge, range filter, writers) lives in
`ExportCore.{h,cpp}` and is unit-tested by a standalone console test built with `cl.exe`.
`Export.{h,cpp}` adapts the fb2k library/index data into `ExportCore` inputs and runs it in a
`threaded_process`. `preferences.cpp` + the `.rc` provide the UI.

**Tech Stack:** C++17, foobar2000 SDK, WTL/ATL dialog, RapidJSON (bundled), MSBuild v143.

Spec: `docs/superpowers/specs/2026-11-28-playcount-export-design.md`

---

## File map

| File | Responsibility |
|---|---|
| `src/ExportCore.h/.cpp` (new) | `TrackMeta`, `Listen`, `DateRange`, `collectPlays()` (merge + filter), `writeListenBrainz()`, `writeLibreFm()`. No fb2k includes. |
| `tests/ExportCoreTests.cpp` (new) | assert-based tests for ExportCore. |
| `tests/run_tests.bat` (new) | builds & runs tests with cl.exe via vcvars64. |
| `src/Export.h/.cpp` (new) | `ExportOptions`, `RunExport()` — library walk, hash dedupe, metadata, threaded_process, file I/O, popups. |
| `src/PlaycountConfig.h/.cpp` | Rename `UnusedBool2/3/4` → `ExportLastfmPlays` / `ExportFoobarPlays` / `ExportFormatListenBrainz`. Their persisted defaults (false/true/true) already equal the desired defaults, so no config version bump is needed. |
| `src/resource.h`, `src/foo_enhanced_playcount.rc` | New "Export plays" group + controls; dialog taller. |
| `src/preferences.cpp` | Bind checkboxes, handle combo, date pickers, Export button. |
| `src/foo_enhanced_playcount.vcxproj(.filters)` | Add new files. |

## Tasks

### Task 1: ExportCore + tests
- [x] Write `tests/ExportCoreTests.cpp` covering: foobar-only, lastfm-only, merge drops foobar
      play within `[s, s+len+60]`, merge keeps play outside window, one scrobble absorbs at most
      one play, range from-only / to-only / both (inclusive), output sorted; JSON writer output
      (fields present/omitted, escaping); TSV writer (tab/newline sanitising, empty fields).
- [x] Run `tests\run_tests.bat` → fails to compile (no ExportCore).
- [x] Implement `src/ExportCore.h/.cpp`.
- [x] Run `tests\run_tests.bat` → all pass.
- [x] Commit.

### Task 2: Config fields
- [x] Rename the three unused bools in `PlaycountConfig.h/.cpp`; build.
- [x] Commit.

### Task 3: Export runner
- [x] Implement `src/Export.h/.cpp`; add to vcxproj/filters; build Release x64.
- [x] Commit.

### Task 4: Preferences UI
- [x] Add resource IDs and controls; wire up `preferences.cpp`; build Release x64 and Win32.
- [x] Commit.

### Task 5: Manual verification (in foobar2000)
- [ ] Ranges: blank/blank, from only, to only, both, from > to (error).
- [ ] Sources: foobar only, last.fm only, both.
- [ ] JSON validates (`elbisaur import --preview`), TSV loads with `libreimport.py` reader.
- [ ] Cancel mid-export leaves no file.
