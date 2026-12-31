# Windows notes

Why parts of qimgv are built the way they are on Windows, and what has been
measured. This is reference material, not a task list.

- Building and toolchain setup: [BUILDING.md](BUILDING.md)
- Contribution rules, code style, the measurement expectation: [CONTRIBUTING.md](../CONTRIBUTING.md)
- Installing a release: [INSTALL.md](INSTALL.md)

Windows is the supported target. Linux is built by CI as a check that the code
stays portable; macOS is not. No release artifacts are produced for either.

---

## Platform quirks

Each of these was found by building and running on Windows, and each is fixed.
They are written down because none of them reproduces on Linux, so the reasoning
behind the workaround is not recoverable from the code alone.

- **`cmake --preset dev` failed to generate.** `mingw-w64-ucrt-x86_64-mujs`
  ships a `.pc` file with hardcoded MSYS paths (`Cflags: -I/ucrt64/include`)
  instead of `${prefix}`-derived ones, so pkgconf has nothing to relocate and a
  native CMake cannot resolve the result. mpv pulls mujs in through
  `Requires.private`, which is why only the mpv plugin broke. Worth reporting
  upstream to MSYS2; `cmake/PkgConfigFixup.cmake` repairs it locally.
- **`cmake --preset dev` stopped at "libmpv not found" after an MSYS2 update.**
  mpv's `.pc` file requires `lua5.1 >= 5.1.0`. In December 2026 LuaJIT took the
  place of Lua 5.1 there, and it gives its own version, 2.1. pkgconf then refuses
  mpv altogether, although linking to libmpv needs nothing of Lua.
  `plugins/player_mpv/CMakeLists.txt` now looks for the library itself if
  pkg-config does not offer it.
- **exiv2 0.28 dropped its wide-path API.** The only `open()` left takes a
  narrow `std::string` that the CRT decodes with the ANSI codepage, so EXIF on
  any path outside CP1252 failed. `main()` now puts `LC_CTYPE` in UTF-8 mode.
  Verified with a Cyrillic + Japanese filename.
- **LTO is off on MinGW.** GCC mis-handles COMDAT sections for
  virtual-destructor thunks; every multiply-inherited widget produced a
  "multiple definition" link error. Not an ODR bug in our code. This makes
  `release`/`windows-msys2` slightly slower than the Linux equivalents.
- **Animated AVIF was silently dead.** `kimageformats` ships `kimg_avif.dll`
  but only *optionally* depends on `libavif`, so the plugin installed and then
  failed to load. Same for HEIF and RAW. Added to both `setup-msys2.sh` and the
  CI job. Always confirm with `--build-options` rather than assuming.
- **Animated AVIF was misdetected as video.** Mime databases sniff ISOBMFF by
  major brand, and ffmpeg writes `avis` for a sequence, which Qt's built-in
  copy of freedesktop.org.xml maps to `video/quicktime` — so the file would
  have gone to mpv instead of `QMovie`. `detectFormat()` now lets the ftyp
  brands override. Two format tests were failing on this.
- **The video had no background under it**, so the transparent parts of a
  ProRes 4444 clip showed the user's desktop. Nothing in the video path painted
  one: `VideoPlayerInitProxy::paintEvent` was empty and the proxy,
  `VideoPlayerMpv` and `MpvWidget` are all `WA_TranslucentBackground`. Harmless
  while mpv composited onto black itself; once `background=none` made the alpha
  real, those pixels went straight through the window.

  The important part: **painting a background on an ancestor widget does not
  work.** With a translucent top-level, Qt hands the QOpenGLWidget's alpha
  directly to the window surface instead of blending it against the backing
  store, so the GL rect punches through regardless of what is painted beneath
  it. Verified in isolation — a parent filled bright red is not visible at all
  through a transparent GL child.

  The composite has to happen inside `MpvWidget::paintGL()`, where we still own
  the alpha: mpv renders (wrapped in `beginNativePainting`), then the app
  background is painted underneath with
  `QPainter::CompositionMode_DestinationOver`. The colour comes from the app
  through `VideoPlayer::setBackgroundColor()` and tracks the theme, fullscreen
  state and `backgroundOpacity` exactly like the image viewer.

  mpv's own letterbox bars are opaque and are not covered by that composite, so
  `background-color` is pushed to mpv as well, otherwise the bars stay black and
  seam against the rest of the window.
- **The plugin ABI had two hand-maintained copies.** `videoplayer.h` and
  `videoplayer.cpp` existed byte-for-byte in both `qimgv/gui/viewers/` and
  `plugins/player_mpv/src/`, defining the same class whose vtable qimgv calls
  across the DLL boundary. Adding one virtual to the app's copy is enough to
  make the two disagree, which is silent memory corruption rather than a build
  error. The plugin now compiles the app's copy; its `src/` duplicates are gone.
- **Landing on a video closed and reopened the window.** `initPlayer()` is
  lazy, so the first video adds the plugin's `QOpenGLWidget` to a window that
  is already on screen; Qt then switches the backing store to a
  texture-composited one, which on Windows destroys and recreates the native
  window. Confirmed in isolation — the `HWND` changes. Since Qt 6.8 all that
  matters is whether the native window was made for OpenGL, so
  `createNativeWindow()` has it made that way from the start and the `HWND`
  stays put. Up to 2.1.1 an empty hidden `QOpenGLWidget` in the window did this,
  and it still does with an older Qt and on the other platforms, but it also has
  Qt draw everything through OpenGL. On Windows that meant loading the graphics
  driver before the window could appear, for every image. Trade-off: the first
  video after an image now waits for the driver, about 0.4 s, once per session.
- **Changes by other programs were noticed in the first folder only.** The
  thread that watches a folder went on after it had been told to stop, so for
  the second folder it counted as running and was not started again. (On Linux it
  did stop, 0.3 s later, so there about every other folder was watched.) Since
  2.1.2 every folder has a watcher of its own, and the one before it goes away by
  itself. The window must not wait for that. Calling off the request for changes
  takes 0.01 ms for a local folder, which makes waiting look harmless, but for a
  folder on a network drive it takes an answer from the server, and without one
  the window would freeze.
- **A file that is saved is reported as removed.** Most programs save by putting
  a new file in the place of the old one, each in its own way, and Windows
  reports every step of it: the old file is removed or gets another name, and
  then there is a new one. Even renaming `B.png` to `b.PNG` is reported as a
  removal of `B.png` first. Up to 2.1.1 qimgv believed that and went on to the
  next file, which Delete then would have removed instead. So a report only says
  which names to look at, and `DirectoryManager::refreshEntry()` brings the list
  in line with what is on the disk. A file that gets another name is followed only
  if nothing has the old name now, or something that was on the list before, as
  when a folder is renumbered. Otherwise it was put aside for a new version. Some
  programs do that before the new one is there, for half a millisecond or so,
  which is why the watcher waits 0.1 s before it reports anything.
- **Qt Test output is invisible under ctest on Windows.** Qt routes it to
  `OutputDebugString` whenever stderr is not a tty, so a failing test printed
  nothing but an exit code. The test targets now set `QT_FORCE_STDERR_LOGGING`.

---

## Performance: what was measured and what was decided

An audit listed eight structural problems; all eight were worked through. What
follows is what each turned out to be, because two were not what the audit
assumed and one was deliberately left alone. Everything here was measured on a
generated 20,000-file corpus, not estimated -- the numbers are the reason the
code is shaped the way it is, so change them only with new measurements.

1. **No thumbnail-view virtualization.** *Skipped, deliberately.* The audit
   called this "almost certainly the largest directory-open cost". Measured, it
   is not: `populate()` for 20k items takes 82 ms in `FolderGridView` and 48 ms
   in `ThumbnailStrip`. The real cost was the directory scan (item 2). Building
   every widget up front does cost memory — 130 MB to 258 MB across 20k — and
   the maintainer's call was that memory is not the constraint for realistic
   folders. Virtualizing a `QGraphicsView` is a large, regression-prone change
   for a cost that was already paid down elsewhere.
2. **Directory scanning was synchronous on the GUI thread.** Enumeration now
   runs on a single-threaded pool and the result is delivered by queued signal;
   a stale scan is discarded by generation counter. Opening a 20k folder went
   from 3.54 s to 0.69 s before the window appears. Sorting stayed on the GUI
   thread on purpose: `QCollator` is not thread-safe, and re-sorting 20k names
   is 45 ms against ~1.8 s to enumerate them. `setDirectoryRecursive()` is
   still blocking — `--gen-thumbs` reads the list on the next line.
   Since confirmed against the slow NAS this was written for, side by side with
   2.0.0: that release freezes the window until the listing lands, the dev build
   stays responsive throughout. This was the hang. The synchronous decode in
   `Core::loadPath()` is still there and is *not* what the maintainer was hitting
   — worth revisiting only if an uncached file over a slow share turns out to
   freeze the window on its own, which has not been observed.
3. **`DirectoryPresenter::onThumbnailReady` was O(n²).** `indexOfFile` and
   `indexOfDir` are now backed by lazily-rebuilt path→index hashes, invalidated
   at the 15 sites that mutate the lists. Sweeping `indexOfFile` across 20k
   files: 1885 ms to 1 ms. Navigating a whole folder: 1870 ms to 1 ms.
4. **21 `qApp->processEvents()` call sites.** Not removed — the risk the audit
   flagged is real. Instead the ones that run while the folder view or the
   thumbnail strip is being filled now pass `ExcludeUserInputEvents`, so a
   nested loop there can no longer deliver a click or a keypress into a
   half-built widget tree, and `populate()` refuses re-entry and coalesces the
   pending count. Since 2.1.2 the two that run while a file is being put on
   screen do the same: a keypress handled in there opened the next file first,
   and then the one before it took its place. What the folder watcher reports
   still comes in, so the file may be gone by the time it is shown, see
   `ViewerWidget::showCount()`. The others still deliver input, closing the
   window included, so whatever follows them has to allow for that.
   `Core::showGui()` is an example.
5. **`ThumbnailerRunnable::generate` built a `QPixmap` on a worker thread.**
   `Thumbnail` now carries a `QImage` and creates the `QPixmap` on first use,
   which is always on the GUI thread.
6. **`ImageLib::scaled_CV` had a dead branch.** The equal-size case now returns
   a copy of the source instead of a null image.
7. **Thumbnail cache saved PNG at "quality 15".** Now 50. Per 200x200
   thumbnail: 2.99 ms to 1.12 ms, for 9149 to 9937 bytes. Past 80 compression
   effectively switches off and the same file becomes 160 KB.
8. **`DeviceCoordinateCache` disabled on fractional DPI.** *The workaround was
   kept, and a bug next to it fixed.* Rendering the grid at
   `QT_SCALE_FACTOR=1.5` with the cache on and off, 13.5% of pixels differ by
   up to 231/255 — the cache still lands the item on a different pixel grid on
   Qt 6.11, so enabling it would have been wrong. The actual defect was that
   the check only ever switched the cache *on*: a widget built while the
   primary screen was at 100% kept its cache after moving to a 150% monitor.

Two other bugs surfaced while working through the above and are fixed:
`--gen-thumbs` silently generated nothing after the scan went async, and the
transparency grid never reached video with an alpha channel.

---

## The first start after a reboot

It used to take 3 to 6 seconds, and every later start half a second. The
difference is the virus scanner. Windows Defender checks a DLL when it is first
loaded, whoever loads it has to wait, and a reboot makes it forget what it has
checked. qimgv comes with over 200 DLLs and loaded some 130 of them, 243 MB,
before its window, nearly one by one. Not a tenth of the time went into reading
them.

How long a check takes depends on whether Defender knows the contents, from this
file or any other: around 3 ms per MB if it does, 12 if it does not. Using a DLL
does not make it known. Most of those of a 2.1.1 that had been installed for
weeks still were not.

There are two ways to make that faster, loading fewer DLLs before the window and
having several checked at once, and qimgv does both. From 2.1.1 to now:

| | window | JPEG on screen | video on screen |
|---|---|---|---|
| First start, DLLs unknown to Defender | 3.7 → 0.8 s | 3.9 → 1.0 s | 6.1 → 2.2 s |
| First start, DLLs known to it | 1.6 → 0.3 s | 1.8 → 0.5 s | 2.9 → 1.3 s |
| Later starts | 0.45 → 0.11 s | 0.56 → 0.24 s | 0.78 → 0.79 s |

Measured on a Ryzen 7 7800X3D with an NVMe drive, a GeForce RTX 5080 and
Defender: the first row emulated as described below, the second after a real
reboot.

- **Image plugins are loaded after the window.** Qt loads all of them to tell
  which formats it can read, and they bring the codecs with them. So nothing that
  runs before the window may call `QImageReader::supportedImageFormats()` or
  `supportedMimeTypes()`, or their `QImageWriter` counterparts.
  `Settings::isSupportedFormat()` answers for one format and loads just the
  plugin for that one; the pattern for listing a folder, which does take them
  all, is put together by the worker that lists it. A start with a folder still
  has to wait for them, as the folder view loads its icons before the window
  shows, and Qt lets that wait until the worker is done with the plugins. That
  is about 0.1 s in the package.
- **The graphics driver is not loaded for the window.** That took 250 ms for
  drawing through OpenGL and another 100 ms for a look at the graphics cards
  through Direct3D 9, on every start. `createNativeWindow()` has the details.
- **The update check starts a second after the window has appeared.** It loads
  the network and TLS libraries.
- **`qimgv.exe` is a small launcher, and the application is in `qimgv.dll`.**
  Windows loads the DLLs a program is linked with before it runs any of its code,
  so it takes another program to do something about it. While its main thread
  loads `qimgv.dll` the usual way, up to 8 more open the DLLs listed in
  `preload.txt`, and Defender checks these in parallel. `package-windows.sh`
  writes that list with the help of `ldd`. A build that was never packaged has
  none and starts as if there were no launcher. With 8 threads the largest DLL
  takes as long as all the others together; 16 were slower.

Tried and left out:

- Loading the graphics driver in the background after the start. It makes the
  first video up to 0.2 s faster, but everybody else would load it for nothing.
  It would also mean creating an OpenGL context on another thread, and Qt
  registers its window classes without a lock.
- Setting up the MIME database on a second thread: no difference in 25
  alternating runs.
- A smaller `libicudt78.dll`. That one file takes 0.6 s to check, and with only
  the data that qimgv needs 0.07 s, for a window 0.1 s earlier. It would have to
  be built and shipped by us, though.

Not tried: signing the DLLs. It is hard to say what that would bring. With nine
signed DLLs of other programs, unknown to Defender, the check of Qt's four took
four to six times as long once the signature was taken out, and for the other
five it made no difference.

**What to look out for.** When something new is loaded before the window, nothing
breaks; the first start is just slower again. `test_startup.cpp` watches over the
first two points above by looking at what is loaded when the window appears, and
`test_directorymanager.cpp`, `test_formatdetect.cpp` and `test_nativewindow.cpp`
over the places that used to get them wrong. For anything else, start qimgv
without a file, look at which DLLs it has loaded, for example with Process
Explorer, and compare that with the first part of `preload.txt`. With a file
there are many more: right after the window, the listing of its folder loads all
the image plugins.

**Measuring it.** A second start says nothing, and a reboot for every
measurement is slow. Defender also checks a DLL again once something was written
to it. It does so in the background after a moment, however, so the write has to
happen at the last moment. That takes a small program, which is not in this
repository: it holds an oplock on every DLL of the package and changes each one
when qimgv opens it. The checksum in the PE header is a good place, as Windows
does not look at it. Writing the same bytes again works too, but then it is up to
Defender whether it takes the contents for known. Test packages that had been
started dozens of times were unknown to it all day, and known after the next
reboot. Take several runs and the median, the first one after a break is always
slower.

---

## Verified by hand

Things a person sat down and checked, which CI does not cover and which are not
re-derivable from the source.

| Area | Status |
|---|---|
| Animated AVIF | **verified end to end** on Linux *and* Windows — real ffmpeg/libaom file, `QImageReader` reports 10 frames, `QMovie` decodes all 10, and it animates in the running app |
| ProRes 4444 alpha *decode* | **verified** — libmpv reports `pixelformat=yuva444p12`, `alpha=straight`, and accepts `background=none` |
| ProRes 4444 alpha *compositing* | **verified** — transparency is visible and composites against the app background. Two bugs found doing it, both fixed; see "Platform quirks" above. |
| VP8, VP9 and HEVC alpha | **verified** with mpv 0.42 and FFmpeg 9.1 — in the window the transparency grid shows through all three, also after jumping and looping, and their thumbnails are transparent. Each needs options of its own, see `videoalpha.h`. With FFmpeg 8.1, HEVC stays on black: from FFmpeg's list of formats, mpv takes the one without alpha there |
| Directory scan on a slow network share | **verified, A/B against 2.0.0** — 2.0.0 locks the window until the listing finishes, then snaps back. 2.0.1 stays responsive throughout, zoom and pan included. Only next/previous image is inactive, for the few seconds the listing takes, and it now says so. |
| Windows GUI | verified — every keyboard shortcut does its job; rendering, directory scan and title metadata all correct |
| Windows portable package | verified — `package-windows.sh` produces a `build/dist/` that runs with MSYS2 off `PATH`; avif/heic/jxl/webp/tiff all `[x]` |

Still unexercised: HiDPI at 125%/150% used by hand on a real monitor. It has
been compared at `QT_SCALE_FACTOR=1.5` by rendering the folder grid offscreen and
diffing it, which is not the same thing.

---

## Known limitations

- **APNG does not animate**, and this is not a bug in qimgv. No maintained Qt 6
  APNG plugin is packaged by mainstream distros. `detectAPNG()` is correct and
  the gate on a present `apng` reader is deliberate — qimgv shows frame 1 rather
  than claiming an animation it cannot play. Building
  [QtApng](https://github.com/Skycoder42/QtApng) would fix it.
- **Some transparent videos stay opaque.** FFmpeg does not decode the alpha
  channel of DNxHR, H.264 and VVC, and gives mpv that of HEVC only since version
  9. qimgv looks for the one of HEVC in MP4, MOV and Matroska files, not in `.ts`
  or bare streams, and copying such a video with ffmpeg or MKVToolNix usually
  damages it. AV1 has no agreed way to store one in a video. And a video that
  shows its alpha channel as a second half of the picture, as some web players
  and effect packs want it, is an ordinary video to everyone else.
- **An opaque part of a transparent VP8 or VP9 video is not shown**, as when two
  clips have been joined without encoding them again. FFmpeg's decoder gives out
  no pictures without an alpha channel once it has seen one: the last one stays
  while the sound goes on, and without sound the video starts over.
- **VP8, VP9 and HEVC with alpha are decoded on the CPU**, because the decoders
  of graphics cards leave the alpha channel out. An eight-core desktop CPU plays
  4K at 60 frames per second in VP9, and only just in HEVC. A jump in Full HD
  takes more than half a second in VP8, since the decoder has to start ahead of
  the place: ffmpeg gives the alpha channel keyframes of its own. After a jump to
  where only the sound goes on, seconds after the last picture, that picture may
  be opaque.
- **Without a usable OpenGL driver, videos do not play and the picture
  freezes.** With the first video Qt starts to draw the window through OpenGL,
  so from then on it keeps showing what it showed last, while the title moves on.
  That takes OpenGL 2, which some virtual machines and PCs without a graphics
  driver do not have. Up to 2.1.1 the window stayed empty there from the start.
- **`MapOverlay` is dead code.** ~320 lines, a minimap widget, zero
  instantiations anywhere in the tree, still compiled into the binary. It was
  kept and fixed (its `enterEvent` had the wrong Qt6 signature) only because it
  was the sole thing the pre-existing test covered. Delete it, or wire it up.
- **LTO is off on MinGW**, so `release` and `windows-msys2` builds are slightly
  slower than the Linux equivalents. See "Platform quirks" for why.

---

## Driving the app for a test

Synthetic input — `SendKeys`, `SendInput`, with or without real scan codes —
does not reach the window. Posting the messages does, though:
`PostMessageW(hwnd, WM_KEYDOWN / WM_KEYUP, vk, lParam)` to the main window's
`HWND`, with the scan code in bits 16-23 of `lParam` (qimgv maps keys by native
scan code, so `vk` alone is not enough) and bit 24 set for extended keys such as
the arrows. That is how keyboard behaviour of the audio view was checked for
2.1.0, together with `PrintWindow` for screenshots. Mouse clicks still have to
be checked by hand.

A desktop of its own keeps such a test out of your way, and your typing out of
the test: create one with `CreateDesktopW` and name it in `STARTUPINFO.lpDesktop`
when starting both the test and qimgv. The windows open there, unseen, and never
take the focus. Both of the above work on it; `test_startup.cpp` is an example.
Only a key that you hold down while the window comes up, such as Shift, still gets
in the way: nothing over there releases it, so it goes with every key from then
on. Join the two threads with `AttachThreadInput()`, set all keys to released with
`SetKeyboardState()`, and keep them joined. That is also how to hold Shift for the
app, only that Qt goes by `VK_LSHIFT`. With `QT_QPA_PLATFORM` set to
`windows:dialogs=none` the dialog for opening a file is Qt's own. It takes a path
as `WM_CHAR` messages and adds nothing to your list of recent files, but remembers
its folders in the registry, for every Qt program.

Never read pixels through `GetDC()` there, not even the window's own: they can be
those of your real screen, with whatever is open on it. `PrintWindow` with
`PW_RENDERFULLCONTENT` only ever returns the window.

Do not time anything that way, though. Qt looks up the graphics cards twice
before it first uses OpenGL, and on such a desktop that takes 0.24 s each time
instead of 0.07. Windows 11 also slows programs down while nobody can see their
window, there as well as when the display has gone to sleep. A start with a video
then takes a quarter longer. Calling `SetProcessInformation()` with
`ProcessPowerThrottling` for the process turns that part off.

Non-interactive entry points that do work, and are worth reaching for first:

```bash
qimgv.exe --build-options        # Qt versions and every readable image format
qimgv.exe --gen-thumbs <dir>     # thumbnails for a directory, recursively
qimgv.exe <file>                 # opens a path directly
qimgv.exe --version
```

Qt Test output is invisible under ctest on Windows unless
`QT_FORCE_STDERR_LOGGING` is set; the test targets already set it.
