# Coding style

Authoring preferences for new code in this repo. Process doc, not architecture — for what the codebase
*is*, see [README.md](README.md); for how core state changes reach listeners, [notifications.md](notifications.md).

Keep comments terse, and challenge whether the code can carry the meaning instead. Do this every single time when writing a comment.

## C++ / Qt

- **Qt 6.8 is the minimum version: Raspberry Pi OS sets it.** Raise the minimum when Raspberry Pi OS moves to a newer Qt. CI builds only a newer Qt, so it does not catch an API added after the minimum. Check `\since` in the Qt docs, for overloads and operators too.

- **QVariant with a built-in type** (int, uint64_t, QString, ...): pass it directly, e.g.
  `item->setData(column, Qt::UserRole, path)`. `QVariant::fromValue` / `.value<T>()` is machinery for non-built-in and
  registered types. Reading back, prefer the direct named accessor (`.toULongLong()`) over the template form.

- There is `mv(x)` macro (`cpp-template-utils/lang/utils.hpp`) for spots dense with moves, e.g. a constructor call moving many arguments where `mv` keeps it on one line. But default to `std::move(x)` — the idiomatic shape any reader understands. Don't convert existing code either way in passing.

- **No signals in the class, no `Q_OBJECT` in it.** A receiver needs no meta-object: `connect` asserts the
  macro only on the class that owns the *signal*, and a PMF slot is called directly. `Q_OBJECT` is still
  required for `Q_PROPERTY` / `Q_ENUM`, `qobject_cast` and `findChild<T*>`, string-based `connect` and
  `QMetaObject::invokeMethod`, and QSS type selectors — without it `metaObject()->className()` reports the
  nearest base, so `MyWidget { ... }` in a stylesheet stops matching. Translation context falls back to that
  base class too; that alone is not a reason to add the macro.

- A QStringBuilder expression must not be a ternary operand unless both branches have the same shape:
  `cond ? a % b : a % c % d` fails on clang — two unrelated `QStringBuilder<...>` instantiations with no
  common type — even though MSVC accepts it. Build the string imperatively, or wrap each branch in
  `QString{...}`.

- `x = {}` is ambiguous on GCC and clang when `x` has more than one assignment operator, as `QPersistentModelIndex`
  does (from itself and from `QModelIndex`); MSVC picks one. Name the type: `x = QPersistentModelIndex{}`.

- `qsizetype` and `int64_t` are different types on 64-bit Linux (`long long` and `long`), and the same one on Windows and macOS.
  So these compile everywhere but on Linux: `std::min()`, `std::max()` or `std::clamp()` with both, and an `int64_t` index in
  `QByteArray::operator[]`. Name the type, `std::min<int64_t>(a, b)`, and use `at()` or a `qsizetype` index.

- No raw string literals inside macro arguments (`CHECK(f(R"(...)"))`): MSVC's default preprocessor does not
  recognize them there, so an inner `"` ends the literal (error C3688) and an inner comma splits the argument.
  GCC and clang accept it. Use an escaped literal, or a variable declared outside the macro.

- **Never use `QIcon::cacheKey()` or `QPixmap::cacheKey()`** to identify or compare icons. The key identifies an engine
  or pixel-data instance, not the image: identical icons get different keys, and `QIcon::pixmap()` can return a new key
  per call. Hash the pixels instead; [qt-icon-quirks.md](../qtutils/docs/qt-icon-quirks.md) has the details.

- **A focus proxy's own policy decides click and Tab focus.** A widget whose focus proxy is `Qt::NoFocus` cannot be
  clicked or tabbed into, whatever its own policy. `setFocus()` ignores the policy, so focusing it from code still
  works and hides the defect. Give the proxy the policy the widget needs.

- **Open URLs from a menu action or a dialog button with qtutils' `openUrl`, not `QDesktopServices::openUrl`.** On
  Wayland, Qt launches only after the focus window receives an activation token, and the launch is lost if the menu or
  dialog is destroyed first.

- **Reading files where thin_io is available:** prefer `thin_io::buffered_reader` for small reads that are scattered or
  step back (container metadata, headers, format probing): it serves them from bytes already read, where `QFile` refills
  its 16 KB buffer on any backward seek. The window size is a constructor argument: pick one that fits the reads.
  Reading straight through gains nothing from it, and neither does wrapping it for an API that takes a `QIODevice`.

- **Include order** in a source file, from most specific to most general:
  1. The file's own header.
  2. This repo's headers, grouped by subsystem, one blank line between groups.
  3. `// Submodule includes`, then submodule headers sorted alphabetically by path, no grouping.
  4. Everything else, in this order, one blank line between blocks:
     1. Third-party `<...>` headers, even when vendored.
     2. Qt, with the generated `ui_*.h` first, then sorted alphabetically. One `DISABLE_COMPILER_WARNINGS` / `RESTORE_COMPILER_WARNINGS` pair wraps Qt and any third-party headers that warn.
     3. Platform headers under their `#ifdef`.
     4. Standard library, sorted alphabetically.

  One blank line after 1; two blank lines after 2 and after 3.
  A conditional block holding repo or submodule includes stays where it is; order the rest around it.

- **Assertions:** use the `assert/advanced_assert.h` macros, not `assert`; they log failures in release builds too.
  - `assert_r(cond)` by default: logs, asserts in debug, continues.
  - `assert_and_return_r(cond, value)` to also return `value`; leave `value` empty in a `void` function.
  - `assert_debug_only(cond)` in hot code: debug only, no logging.

- **File-private functions and classes in a `.cpp`:** `static` or an anonymous namespace. `inline` alone keeps external
  linkage: a same-named definition in another translation unit is a silent ODR violation. `static inline` is fine as an inlining hint.

## Concurrency

Any change touching threading or concurrency carries a mandatory dedicated review pass, separate from
reading the diff. The rule, what the pass checks, and why it pays for itself: [threading.md](threading.md).

Use `CInterruptableThread` for owned cancellable threads, and `CBackgroundTask` for one cancellable run whose result
its owner polls for or is notified of. Do not use `std::jthread`; it is unavailable in the supported macOS toolchain.

## Tests

Suite layout and coverage: [testing.md](testing.md).

A test source includes `qtcore_helpers/catch_qt.hpp` (qtutils), never `catch.hpp` directly: it adds the Qt printers,
and every source must see the same ones. Its stream operators let `INFO` and `FAIL` messages take Qt strings without
`.toStdString()`. A test binary links `catch2_runner`, Catch2's implementation compiled once
(`3rdparty/catch2/catch2.pri`, cpp-template-utils), and defines `main()` around `runCatchSession()` from `catch_runner.h`.
It never includes `test_main.hpp`, which compiles the implementation a second time.

A Catch2 test name must select its test on the command line: no `,`, `[` or backslash. `runCatchSession()` fails the run otherwise.

Do not interpolate Catch2 test names into filesystem paths. Test titles may contain characters illegal in
filenames on some platforms, such as `:` on Windows. Use a fixed `QTemporaryDir` template, or sanitize the title
explicitly when retaining it provides real diagnostic value.
