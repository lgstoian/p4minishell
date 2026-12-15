# P4MiniShell Batch App Specification

> **Read this file and you can write batch apps.** It is the single complete
> reference for the `.bat` language that runs on the P4MiniShell firmware
> (ESP32-P4 + ESP32-C6, DOS-shaped shell). For the full shell command surface
> see [`command.md`](command.md); for the native C SDK see [`SDK.md`](SDK.md);
> for architecture see [`documentation.md`](documentation.md); for the
> step-by-step tutorial see [`tutorial_batch.md`](tutorial_batch.md).

- **Version:** v1.7.5 · **Line endings:** CRLF or LF · **Encoding:** UTF-8
  (FATFS long filenames are UTF-8) · **Size:** ≤128 KB runs RAM-resident
  (`P4_CONFIG_BATCH_FILE_MAX_BYTES`); larger files stream from SD with
  identical semantics.

**Marker contract (v1.6 + DOS redesign).** The consolidated 21 reference `.bat`
apps (40 → 21; the deprecated apps were migrated) emit an additive `[M-RICH-*]` block that exercises `str /rev|/count|/pad`, `map
/values|/incr`, `for /K`, `func`/`return <expr>`/`%RESULT%`, `trap /on` and the
new surface verbs. These markers are **additive**: every pre-existing `[M-*]`
marker is preserved, so older suite assertions still match. The host proof is
`python tools/host_apps_gate.py --check` (21 apps, 659 host assertions,
47 honest hardware SKIPs);
hardware-only surfaces are honestly SKIPped. The v1.7 `[M-RICH-*]` marker lines
changed every app transcript; the `tools/appdiff/baseline/*.transcript.txt`
goldens were re-captured on board (v1.7.3: `tools/appdiff.py` 20/20 apps,
0 diffs, V3 closed).

---

## 1. What a batch app is

A batch app is a plain-text `.bat` file on the SD card. No compilation step.
It runs as a command stream on the single command-worker task (foreground
apps share everything: transcript, the class-tagged RAM environment (64 global + 32 frame-local + 256 array + 64 map = 416 slots), cwd, and
ERRORLEVEL with the whole shell — see §3). A `start`ed background job is
the isolated case: it reads the global environment but `set` lands in a
lazily-allocated job-private overlay (freed at job exit), and its `himem`
blocks are owner-tracked, quota-capped, and freed at exit — so a background
`set`/alloc never leaks into the foreground (no TSRs). Aliases stay global.

**Discovery.** A file becomes an app by living on `PATH` (default `sd:/`),
under `sd:/APPS`, or under `usb:/APPS`, with an optional
`<drive>:/APPS/<NAME>.APPINFO` metadata file. `launch` lists discovered apps
(never shadowing a built-in); `launch <name>` runs one. The boot
`LAUNCH_APP=` CONFIG.SYS directive can auto-launch after `AUTOEXEC.BAT`.

**Drive-aware paths (v1.4.3).** The shell sets `APPDRIVE` (`sd:` or `usb:`),
`APPROOT` (the script's directory) and `APPNAME` while an app runs, so an app
writes `%APPDRIVE%/NOTES` rather than `sd:/NOTES` and keeps its data beside
it on either drive. `apps/push_apps.py --drive usb:` deploys the identical
bundle. A store that must stay on SD (the service registry) is marked as such
in the script. See A5 for the variable table.

**Minimal app (`HELLO.BAT`):**

```bat
@echo off
echo Hello, %1!
exit /b 0
```

Run it: `hello world`, or `launch hello`.

**Hybrid apps (a shim over a C entry).** A batch file is also the launch
contract for apps whose heavy lifting is in C. The shim declares itself with
`type=hybrid` in `APPS/<APP>.APPINFO` and `entry=<name>`, then calls the
linked-in entry by name as if it were a command — the shell dispatches it,
its stdout is the transcript, and its return value is ERRORLEVEL:

```bat
@echo off
rem FRONT.BAT - hybrid shim driving the linked `hello` entry
set MYAPP_MODE=full
hello %*
if errorlevel 1 echo [M-MYAPP] failed
exit /b %ERRORLEVEL%
```

That is the whole mechanism: no new runtime, no `dlopen`. `launch /list` tags
the shim ` [hybrid]`. The frozen contract and the C side live in
[`ABI.md`](ABI.md) and [`tutorial_native.md`](tutorial_native.md).

---

## 2. Lines, echo, comments, continuation

- `@` as the first character suppresses per-line echo for that line;
  `@echo off` silences the file (restored per frame).
- `echo.`, `echo/`, `echo(`, `echo:` print a blank line (DOS parity); with
  text after the separator (`echo.Hello`) that text prints, so portable
  scripts keep their blank-line idioms. The glued text is literal: `echo.on`
  prints `on` and never toggles batch echo (only the exact `echo on` does).
- `rem <text>` and `::` are comments, **opaque to end of line**: `rem a | b`
  never pipes, `rem x > f` never writes. (The comment gate runs before the
  chain/pipe/redirect parsers.)
- A trailing `^` joins the next physical line (bounded by
  `P4_CONFIG_LINE_CONTINUATION_MAX` = 8). An escaped `^^` is a literal caret,
  not a continuation.
- Nesting is capped at 4 levels (`P4_CONFIG_BATCH_DEPTH_MAX`); every nested
  line re-enters the full pipeline (expansion + redirection).

---

## 3. Batch process model (the contract)

| Concern | Definition |
|---------|------------|
| **stdout** | Every command's transcript output; captured by `>` / `>>`. A batch line inherits the caller's redirect. |
| **stderr** | Not a separate stream. Errors interleave on the transcript; failure is signalled by ERRORLEVEL. |
| **stdin** | The storage input-redirection slot: a `< file`, a pipe stage, or an explicit filename. Consumed by text tools (`sort`, `more`, `find`, …), by `for /f` over an empty set, and by `set /p NAME=< file` (one line). The interactive key queue backs `set /p` / `pause` / `choice` when no redirect is active. |
| **argv** | `%0` = script name, `%1`..`%9` = caller arguments, `%*` = everything from `%1`. `call` / `call :label` / `gosub` push a fresh frame; `shift` slides it. |
| **cwd** | RAM-only current directory (storage-owned). Relative paths resolve at run time. |
| **PATH** | RAM-only `PATH` slot (default `sd:/`). Resolution tries the literal name, `name.bat`, then each `;`-separated PATH entry with both forms. |
| **environment** | 416 class-tagged slots (`P4_CONFIG_ENV_VAR_MAX` global 64, plus frame-local, array and map pools), session-global. `set`
/ `set /a` / `set /p` / `calc` mutate it; `call <file>::<routine>` isolates it; `setlocal` / `endlocal`
snapshot/restore it (a scope left open is unwound on frame return). A `start`ed job writes a private overlay instead (see §1). |
| **errorlevel** | Integer exit code. Read with `if errorlevel N` (true when ≥ N) or `%ERRORLEVEL%`; set by commands, `choice` (1-based key index), `exit /b N`, `return N`. |

---

## 4. Quoting, chaining, pipes, redirection

One scanner backs all five surfaces, so they never disagree. Rules:

- `"text"` groups **with** `%VAR%` expansion; `'text'` groups **literally**
  (no expansion); `^c` escapes one character (`^&` `^|` `^>` `^"` `^^` `^%`).
- **Chains:** `&` always runs the next link, `&&` runs on success, `||` runs
  on failure. Splitting happens *before* expansion, so a variable whose value
  contains `&` cannot inject a command.
- **Pipes:** `cmd1 | cmd2 | ...` (up to `P4_CONFIG_PIPE_STAGE_MAX` stages).
  Each stage but the last spools to an SD temp file under `sd:/tmp` (shared
  temp core, boot-cleaned); the next stage reads it. A `.bat` file can sit
  mid-pipeline (stdin via `for /f ... in ()`, `set /p NAME=<`, or a text
  tool; stdout via `echo` / `>`).
- **Redirection:** `>` / `>>` capture stdout (transcript delta), `<` feeds
  stdin. Quote-aware; last occurrence of each direction wins (COMMAND.COM).
  Target paths resolve against the cwd. A bare operator with no target
  (`echo hi >`) is a syntax error (ERRORLEVEL 2). A `0`/`1`/`2` glued
  before the operator is a stream handle and merges into the one transcript
  stream (`2>` behaves as `>`; there is no separate stderr). DOS devices:
  `> NUL` discards, `> CON` prints to the transcript, `< NUL` reads
  end-of-file, `< CON` reads the console. A line of only redirections
  (`> f`) truncates/creates the file. On a guarded line (`if`/`for`/`while`)
  a redirection belongs to the body and is evaluated only when the body
  actually runs (a false `if ... echo x > f` never truncates `f`, V38).
- A batch file is a valid pipe stage and a valid redirect target/source.

---

## 5. Variables and expansion

Names normalize to upper case; allowed characters: letters, digits, `_`,
`[`, `]`. `set NAME=` (empty) clears the slot. `set` with no args lists the
table. `set NAME` prints one value. Undefined `%VAR%` expands to empty (so
`if "%var%"==""` works).

| Form | Meaning |
|------|---------|
| `%VAR%` | Environment value (empty when undefined). |
| `%APPDRIVE%` `%APPROOT%` `%APPNAME%` | Published by the shell for the running `.bat`: `sd:`/`usb:`, the script's directory, and its stem. Set for a top-level script, restored when it returns; library routines keep the app's values. Apps use `%APPDRIVE%` so the same file runs from SD or USB. |
| `%TUICOLS%` `%TUIROWS%` | The live logical grid to lay out against: 100 columns and 30 rows in landscape, and at least the 80-column floor with extra height in portrait (88x97 on the 720x1280 portrait app slot). Set per frame and restored when the script returns. `apps/APPLIB.BAT` derives every frame from them. |
| `%0` `%1`..`%9` `%*` | Script name / caller args / all args from `%1`. |
| `%%` | Literal `%`. |
| `%ERRORLEVEL%` | Current errorlevel as decimal. |
| `%ERRCODE%` | Last specific error code (from `error_strings.h`) as decimal. |
| `%ERRMSG%` | Short status word from ERRORLEVEL (`success`/`error`/`usage`). Virtual and read-only: `trap` does **not** write it (see `%TRAP_MSG%` below). |
| `%TRAP_CODE%` `%TRAP_MSG%` | Ordinary variables published by a firing `trap` (or by `trap /raise`): the decimal code and the message. Unlike `%ERRCODE%`/`%ERRMSG%` they are normal writable slots, so a script can set or inspect them like any other variable. |
| `%RESULT%` | Ordinary frame-local slot published by `return <expr>` inside a `func NAME [args]` routine. Numeric expressions (including arithmetic on `%1..%9`) produce decimal text; an undefined bare name is returned as text. |
| `%DATE%` `%TIME%` | `MM-DD-YYYY`, `HH:MM:SS` (device clock). |
| `%RANDOM%` | `0..32767`. |
| `%CD%` | Current directory. |
| `%~[f expert][d][p][n][x][s]N` | Argument modifiers: `f` full path, `d` drive (always empty on FATFS), `p` directory with trailing `/`, `n` base name, `x` extension, `s` accepted/ignored. |
| `%VAR:~start[,len]%` | Substring: `start` kept from 0; negative counts from the end; negative `len` drops that many from the end. `%S:~1,3%`, `%S:~-2%`. |
| `%VAR:old=new%` | Replace every (case-insensitive) `old` with `new`. `%P:l=L%`, `%P:o=%` deletes. |
| `!VAR!` | Delayed expansion: same named values and `:~`/`:` forms as `%VAR%`, but resolved at execution time. Only inside a `setlocal enabledelayedexpansion` scope; otherwise literal. `!!` is a literal `!`, `^!` never expands, `'...'` stays literal. |
| `^%` | Literal percent (never expands). |
| `%%k` / `%%l` in `for /K` | Map key bound to `%%k` and its **live** value bound to the next letter (`%%l`); both re-read from the map on every iteration. |
| `'...'` | Single-quoted runs stay fully literal. |

`local NAME=value` is a guarded front door over the one `set` implementation: inside a `call :label` / `gosub` scope it assigns into the existing frame-local slot class (same lifetime as other call-scope temporaries, no new variable table); outside one it refuses with ERRORLEVEL 2.

**`%%` vs `%`:** batch files write `%%v` (the doubled percent is the file
escape); the interactive prompt writes `%v`. The `for` loop variable accepts
both. Inside a batch file, `%%n%%` double-expands one level per nesting pass
(the `call` idiom for indirect/dynamic names, see §6).

**Delayed expansion** (`setlocal enabledelayedexpansion`, restored by
`endlocal` like the variables themselves) makes `!VAR!` read the live table
at execution time instead of parse time — the loop-safe form:

```bat
setlocal enabledelayedexpansion
set /a n=0
while n LSS 3 do set /a n=n+1
echo !n! lives here too
endlocal
```

Without the scope, `!n!` stays literal (so existing `Hello!` text never
breaks). `enableextensions`/`disableextensions` are accepted and ignored
(extensions are always on) so portable scripts parse.

---

## 5b. Rendering a web page (`html`)

`html [/no] <file|url>` renders a page through the same browser page engine
as `browser` (DOM, CSS, JavaScript, images, `<canvas>`, HTTP(S)), with the same
opt-in transparency rules. It is a **blocking modal** by default: the script
waits until Esc/q (or `q`/`close` on the serial console) and the previous
transcript returns. Use `/no` when the app must continue immediately; the
page then stays up until the next command or `appmode` exit. Use
`browser back|forward` for navigation; `html` deliberately skips those verbs.

```bat
html %APPDRIVE%/WEB/INDEX.HTML          rem wait for the user
html /no %APPDRIVE%/WEB/INDEX.HTML      rem render and continue
echo [M-WEB-DONE]
```

`emoji` renders through the same page text path; see `command.md` for the
pack format and the retro default. For a thin batch-facing facade over the same
engine, see `webapp` in §5c.

## 5c. The `webapp` facade (batch-facing page verbs)

`webapp` is an additive scripting surface over the **one** browser/HTML/CSS/JS
engine: every subcommand forwards to an existing verb and returns its
ERRORLEVEL. There is no second renderer, JS runtime, colour model or surface.

| Form | Delegates to | Purpose |
|------|--------------|---------|
| `webapp open [/no] <file\|url>` | `html [/no] ...` | Present a page (blocking modal by default; `/no` continues the script). |
| `webapp dump [from] [to] [/a]` | `tui dump ...` | Read the rendered cell grid back as text (1-based rows); `/a` appends one `NNN@start-end:fg` colour-run line per row — the form the host/board suites assert. |
| `webapp css` | `browser css` | Show the parsed rules and computed styles. |
| `webapp js <code>` | `js eval <code>` | Evaluate code in the existing page JS engine. |

The reference app `apps/showcase/SHOWCASE.BAT` (deployed by
`apps/app_manifest.py`) is a batch front door for a webapp page: its webapp leg
opens `%APPDRIVE%/WEB/RICH.HTML` with `/no`, dumps rows 1-8 with `/a`, prints
`webapp css`, and emits `[M-WEBAPP]` / `[M-WEBAPP-DONE]` / `[M-WEBAPP-SKIP]`
markers. A native payload can be added later behind the same `.bat` front door
(the hybrid pattern in §17).

The functional showcase fixtures (`portal.html`, `dashboard.html`,
`article.html`, `form.html`) are rendered through this same facade into DOS-style
proof screenshots — 100x30 CP437 grid, box-drawn panels, CGA palette, chunky
bitmap font, status bars and keyboard menus. Batch apps are expected to follow
that visual direction with distinct boxed screens; the proofs are host-generated
and checked by `tools/visual_proof_gate.py --check` (board-free pre-gate only).

## 6. Arrays (indexed variables)

Brackets are ordinary name characters, so `NAME[index]` slots just work —
no declaration and no new storage. Array slots come from the class-tagged
environment pool (`SHELL_CLASS_ARRAY`, 256 slots), separate from globals
(`SHELL_CLASS_GLOBAL`, 64), frame-locals (`SHELL_CLASS_FRAME_LOCAL`, 32) and
the map store (`SHELL_CLASS_MAP`, 64), so a runaway array can no longer starve
scalar variables. `slots` prints the per-class used/budget table.

```bat
set SPR[0]=10
set SPR[1]=20
echo %SPR[0]%+%SPR[1]%
set /a SPR[0]+=5
calc SPR[1]*2
```

- Indices are text: `SPR[0]` and `SPR[00]` are different slots. Keep one
  convention (decimal, no leading zeros). Keys may be words too
  (`CFG[theme]=amber`) — anything without spaces/`=`/`%`/`!`.
- Dynamic index: precompute with `for /L` (loop var substitutes textually),
  double-expand (`call echo %%SPR[%%i]%%`), or read live with `!SPR[%i%]!`
  inside a delayed scope.
- Iterate one prefix: `for /A %%k in (SPR) do echo %%k=%%l` binds the index
  to `%%k` and the live value to the next letter (`%%l`), in slot order.
  Use letters `a`–`y` so the value letter exists.
- Works in `set /a` (integer math), `calc` (float math, bare `SPR[1]`
  identifiers), `%VAR%` expansion, and the `%VAR:~%` / `%VAR:old=new%` forms.
- Cleanup: `set SPR[0]=` frees the slot. Arrays draw from the 256-slot
  `SHELL_CLASS_ARRAY` budget; globals, frame-locals and maps have their own
  budgets (64/32/64). `slots` prints each class's used/budget, and exhaustion
  is reported by name ("arrays budget exhausted"). A 22-variable game plus a
  10-element array fits; two such games nested do not.

### 6b. String and map helpers (`str`, `map`)

`str` and `map` are pure verb suites over the class-tagged slot pool; neither
adds a second variable store or parser. `map` keys/values draw from
`SHELL_CLASS_MAP` (64 slots), so a large map cannot starve scalars or arrays.

```
str /len VAR                       str /sub VAR START LEN DEST
str /find VAR NEEDLE [IDX_VAR]     str /upper|/lower|/trim VAR DEST
str /rep VAR OLD NEW DEST          str /split VAR DELIM DEST
str /join VAR DELIM DEST           str /fmt DEST "format" args...
str /rev VAR DEST                  rem reverse the value (v1.6)
str /count VAR NEEDLE [DEST]       rem non-overlapping occurrences (v1.6)
str /pad VAR WIDTH DEST [CHAR]     rem right-pad to WIDTH, default space (v1.6)
```

`/rev`, `/count` and `/pad` are the v1.6 additions. Results go to a DEST slot;
`/count` writes the value to `DEST` (or the current errorlevel when omitted).

```
map /set MAPNAME KEY VALUE         map /get MAPNAME KEY DEST
map /has MAPNAME KEY               map /del MAPNAME KEY
map /keys MAPNAME DEST             map /values MAPNAME DEST   (v1.6)
map /incr MAPNAME KEY [STEP]       map /size MAPNAME
map /clear MAPNAME
```

`/keys` and `/values` share the ONE hash-slot collector, so their results line
up; both fill `DEST[0..n-1]` plus `DEST.__len`. `/incr` does an in-place numeric
increment (a missing key starts at 0, default step 1) and is the counter idiom
used with `for /K`. Both suites set ERRORLEVEL 0 on success, 1 on a missing
map/key or out-of-memory, 2 on usage.

---

## 7. `set /a` integer arithmetic

`set /a NAME=<expr>` evaluates over 32-bit signed integers and stores the
result (also prints `NAME=value`); `set /a <expr>` prints without storing.
Undefined variables read as 0, so `set /a n=n+1` works on first use.
Compound assignment (`+=` `-=` `*=` `/=` `%=` `&=` `|=` `^=` `<<=` `>>=`)
applies against the current value. Precedence follows cmd.exe:
`||`, `&&`, comparisons (`==` `!=` `<` `>` `<=` `>=` → 1/0), `|`, `^`, `&`,
`<<` `>>`, `+` `-`, `*` `/` `%`, unary `-` `~` `!`, parentheses. Literals
accept decimal, `0x` hex, and octal. An expression using `&` `|` `&&` `||`
`<` `>` must be quoted at the shell level (those split first).

---

## 8. `calc` floating-point and string calculator

`calc [NAME=] <expr>` evaluates over doubles/strings, stores into an
environment variable when `NAME=` is given, sets ERRORLEVEL (0 ok,
1 domain/syntax, 2 usage). Strings use `'`/`"` with `+` concatenation;
`&H`/`0x` hex literals; `PI` constant; seeded `RAN#`; undefined variables
read as 0.

- Math: `ABS SGN INT FIX FRAC ROUND SQR EXP LN LOG SIN COS TAN SINH COSH TANH
  ASN ASIN ACS ATN FACT NCR NPR DMS DEG` (+hyperbolic `ASINH ACOSH ATANH`),
  `MOD POL REC` (`POL`/`REC` also store into `X`/`Y`).
- String: `VAL VALF STR$ HEX$ BIN$ OCT$ VALB ASC CHR$ LEN LEFT$ MID$ RIGHT$
  UPPER$ LOWER$ TRIM$ INSTR REPLACE$` (`INSTR` returns a 1-based position or
  0; `INSTR(start,text,needle)` starts at a 1-based index like `MID$`).
- Base/unit: `BIN$ OCT$ VALB C2F F2C IN2MM MM2IN LB2KG KG2LB`.
- Financial (HP-12C signs): `PV FV PMT NPER RATE NPV IRR SLN SYD DB`
  (`calc /fin` cheatsheet); dates over epoch-day serials: `DATE YEAR MONTH DAY
  DOW TODAY DATEADD DAYS EOMONTH DATEVALUE DATESTR` (`calc /date`).
- Modes: `calc /deg|/rad|/angle` (trig angle mode), `calc /hex` (print
  integral result as `&H` hex).
- Sampling hook: `plot` evaluates `calc` expressions over the `X`/`T`
  environment variables (restored afterwards).

---

## 9. `if` conditions

```
if [not] [/i] errorlevel N <cmd>      (true when errorlevel >= N)
if [not] [/i] exist <path> <cmd>
if [not] [/i] defined <name> <cmd>
if [not] [/i] <a> EQU|NEQ|LSS|LEQ|GTR|GEQ <b> <cmd>   (decimal, non-numeric = 0)
if [not] [/i] <a>==<b> <cmd>          (string compare)
```

`/i` = case-insensitive string compare. `not` negates every form. There is no
`if/else` keyword — chain two opposite tests or `goto`.

---

## 10. Loops: `for`, `for /L`, `for /f`, `while`

All loop bodies re-enter the full pipeline per iteration (expansion +
redirection apply inside). `^C` / Stop unwinds every loop. `goto` inside a
body breaks the loop (a pending goto always clears on frame return, so it
cannot leak into the caller).

### 10.1 Classic and wildcard `for`

```
for %%v in (a b c) do <cmd>        :: literal token list
for %%F in (*.txt) do <cmd>        :: wildcard expanded via storage
```

The set is tokenised on whitespace; a quoted element is one token, and each
token that holds `*`/`?` is expanded against the filesystem on its own, so
`("*.TXT" "*.BAT")` yields both lists. `%%v`/`%v` substitutes textually per
iteration. At the prompt, `%v` is the loop variable, not a variable reference:
only a name-shaped `%NAME%` token expands (no whitespace, quotes, parentheses
or `=`), so `for %f in (A.TXT) do echo %f` keeps its `%f`.

### 10.2 Numeric `for /L` (cmd.exe parity)

```
for /L %%i in (start,step,end) do <cmd>
```

Counts inclusively; a negative step counts down. The value binds as decimal
text (`n=%%i` works). Bounded by `P4_CONFIG_FORL_ITER_MAX` (100000).

```bat
for /L %%i in (0,1,7) do set SPR[%%i]=0
for /L %%i in (10,-2,0) do echo %%i
```

### 10.3 `for /D` directories and `for /R` trees (cmd.exe parity)

```
for /D %%v in (prefix*) do <cmd>       :: directory names, not files
for /R [path] %%v in (*.txt) do <cmd>  :: recursive files under path (cwd default)
```

`/D` expands wildcard tokens to directories (literal tokens pass through
unverified, like cmd). `/R` walks to `P4_CONFIG_DIR_RECURSE_DEPTH_MAX` (8),
emits full paths, caps at the listing limit, and skips unreadable
subdirectories; an empty set matches everything (`*`).

### 10.4 `for /f` file-line loops

```
for /f "eol=c skip=n delims=xyz tokens=a,b,m-n" %%v in (file-set) do <cmd>
```

Iterates file lines (or the active `< file` / pipe source when the set is
empty, or a command's captured output with `in ('command')`). Options:
`eol=` (comment marker, default `;` like cmd.exe — an explicit empty `eol=`
disables the filter), `skip=` (leading lines; an empty `skip=` skips nothing),
`delims=` (default space +
tab; empty `delims=` = whole line one token), `tokens=` (1-based indices
bound to consecutive letters `%%a %%b ...`; `*` captures the rest).
The mechanism behind BASIC `READ`/`DATA`/`INPUT#` verbs.

### 10.5 `for /K` map keys

```
for /K %%k in (MAP) do <cmd>
```

Iterates the keys of an existing associative map created with `map /set`.
`%%k` binds the key and the next letter (`%%l`, `%%m`, …) binds the **live**
value for that key, through the same one hash-slot collector used by
`map /keys` and `map /values` — there is no second enumeration path. Keys are
visited in the map's internal order; a missing/empty map iterates zero times.
The body re-enters the full pipeline per key, so `%%k`/`%%l` substitute
textually each pass.

```bat
map /set CFG host p4
map /set CFG port 80
for /K %%k in (CFG) do echo %%k=%%l     rem host=p4 then port=80
map /values CFG VALS                    rem VALS[0]=p4, VALS[1]=80
map /incr CFG hits 1                    rem missing key starts at 0
```

### 10.6 `while` condition loops

```
while <expr> do <cmd>
```

Re-runs the body while the `set /a` expression is nonzero
(comparisons/logic per §7, plus the DOS keywords `EQU NEQ LSS LEQ GTR GEQ`
which read like `if`). Bounded by `P4_CONFIG_WHILE_ITER_MAX` (100000);
ERRORLEVEL 0 done, 1 capped/condition error, 2 usage.

**Live values — read this twice.** The pipeline expands `%VAR%` once before
the loop starts, so `%n%` inside would freeze at its entry value. Two forms
stay live:

```bat
set /a n=0
while n LSS 3 do set /a n=n+1        :: bare names read the table per pass
while %%n%% LSS 3 do set /a n=n+1    :: %% re-expands to the live value
```

Rules: never use a bare `<` `>` `&` `|` in the condition (the pipeline
claims them as redirection/pipes first) — the `LSS`/`GTR`/… keywords exist
for exactly this reason. Body `%`-forms likewise re-expand per pass from
pristine text. Countdown: `while n GTR 0 do set /a n=n-1`.

---

## 11. Subroutines: `call`, `gosub`, `return`, `on`, `goto`, `shift`

- `goto <label>` / `goto :eof` (EOF ends the frame like end-of-file).
  Missing label aborts the frame; labels accept `:name` or bare `name`.
- `call :label [args]` / `gosub :label [args]` run a local block, resume on
  `return [code]` / `exit /b [code]` / `goto :eof` / EOF. Missing target sets
  errorlevel 1 and continues.
- `call <file.bat> [args]` runs another file; `call <file.bat>::<routine>
  [args]` / `gosub <file.bat>::<routine> [args]` run a shared-library routine
  with automatic variable isolation (a library routine's temporaries never
  leak; final errorlevel propagates).
- `on <expr> goto|gosub|call <l1>[,<l2>...]` — BASIC computed dispatch: the
  `set /a` index (1-based) selects a target; out of range falls through.
- `switch <value> <m1>:<l1> [<m2>:<l2> ...] [/d:<label>]` — string-match
  dispatch (the string twin of `on ... goto`): first case-insensitive match
  jumps, else the `/d:` default, else fallthrough with ERRORLEVEL 1. Matches
  split on the last `:` so `C:\x:lbl` works; a missing label aborts like
  `goto`. Only in batch files.
- `if <cond> (true-cmd) [else (false-cmd)]` — single-line parenthesized
  groups: the command (or `&`-chained sequence) runs through the pipeline
  when the condition holds, the `else` group when it does not. Groups cannot
  hold unbalanced parens; multi-line branches stay `:label` + `goto`/`gosub`
  subroutines (see §17).
- `shift` slides `%1`..`%9`. `shift /n` slides only `%n` onward (DOS
  parity), leaving `%0`..`%(n-1)` in place; `/0` is a plain shift.
  `proc` introspects the stack (`/args` `/name` `/depth` `/errorlevel`
  `/echo` `/stdin`); `proc /labels` and `proc /goto` report scanned
  labels / pending goto.
- `exit /b [code]` leaves one file; bare `exit` unwinds every level.

### 11.1 `trap` — one-shot error handlers

`trap` installs a handler that fires on a batch line leaving ERRORLEVEL ≥ 2
(the same range `if errorlevel 2` tests). `trap_init()` runs once from
`batch_init()`, resetting the per-frame handler stacks and allocating the
background-slot table, so no handler survives from a previous run.

```
trap :recover              rem install a :label handler for this frame
trap /raise 3 "bad input"  rem raise one by hand: ERRORLEVEL=3, publish variables
trap /clear                rem remove the top handler without firing it
```

The frame loop calls `batch_trap_maybe_fire()` after each line. On failure it
publishes the code as ordinary variables `TRAP_CODE` (decimal) and `TRAP_MSG`
(the message), **pops the handler** and jumps to its `:label` through the
existing pending-goto slot — the very path `goto` uses, with no second
dispatcher or control-flow mechanism. The handler is **one-shot**: it is
consumed before the jump, so an error inside the handler cannot re-enter it
forever; install it again if the frame needs another catch. A line that leaves
ERRORLEVEL < 2 does not fire it.

`trap /raise CODE "message"` sets ERRORLEVEL to CODE and publishes
`TRAP_CODE=CODE` / `TRAP_MSG=message`; a firing handler overwrites both with the
line's ERRORLEVEL and an `errorlevel N` message. `TRAP_MSG` is an **ordinary**
variable (`set TRAP_MSG=...` works); `ERR` and `ERRMSG` remain virtual,
read-only slots and are no longer written by `trap`.

**`trap /on errorlevel|exit|int :label` (v1.6)** subscribes the handler to one
or more explicit events instead of the implicit errorlevel-only default:

```
trap /on errorlevel :onerr              rem same as `trap :onerr`
trap /on errorlevel,exit :onerr          rem multiple events
trap /on int :onbreak                    rem foreground ^C / Stop
```

The handler label must start with `:` and the event list is comma-separated;
an unknown event or a bare label is a usage error (ERRORLEVEL 2). `exit` fires
on `exit /b N` with a nonzero code, `int` turns a foreground break into a jump
to the handler (headless runs have no injected `^C`, so this path is covered by
the Unity suite rather than by a host fixture). All events publish the ordinary
`TRAP_CODE`/`TRAP_MSG` variables and use the same one-shot pending-goto unwind.

```bat
@echo off
trap :recover
trap /raise 3 "bad input"
echo this line is skipped
exit /b 0

:recover
echo failed with %TRAP_CODE%: %TRAP_MSG%
exit /b 1
```

### 11.2 `func` — named local routines with a return value

```
func NAME [args]        rem call the :NAME block; :NAME optional
return <expr>           rem publish %RESULT% and return
```

`func` is deliberately a thin front door over `call :label`: the same
label-call slot saves the caller's arguments, binds NAME's arguments to
`%1..%9`, and the same pending-goto slot jumps to `:NAME`. Inside a `for`/
`while` body it takes the existing inline path. There is no second dispatcher
or frame stack. `return <expr>` evaluates with the `set /a` expression engine
and stores the result as decimal text in `%RESULT%` in the **frame-local** slot
class (same lifetime as other `call :label` temporaries); an undefined bare name
is returned literally, so `return hello` yields `hello`. `return` outside a
scope still ends the file at top level, and a numeric result also becomes the
ERRORLEVEL.

```bat
func double 21
echo %RESULT%                  rem 42
goto :done

:double
return %1*2

:done
```

---

## 12. Input, choice, menus, modals

- `set /p NAME=<prompt>` (add `/T:secs` timeout, `/P` hidden). Empty input
  leaves the variable unchanged. `set /p NAME=< file` reads one line from a
  redirect/pipe instead of the keyboard (BASIC `INPUT#`).
- `pause`, `choice [/C:keys] [/N] [/T:c,secs] [/S] [text]` (ERRORLEVEL =
  1-based key index), `delay <ms>` (pure deterministic wait — melodies and
  demos; unlike light-sleep `sleep`), `title [text]` (session title:
  bare reports it, empty clears it, also listed by `sysinfo`).
- Native modal surfaces (shared `components/modal/` runtime, never a private
  loop): `dialog`, `list` (serial selection is 1-based, ERRORLEVEL is the
  0-based index, `q` cancels with 255), `ask`, `browse`, `view`, `hexview`,
  `form` (multi-field: text/password/check/select/range, `/t:secs`
  auto-cancel; values prefill from and write back to environment variables),
  `menu` (numbered, ERRORLEVEL = index), `notify` (header notification).
- Every key wait is bounded (`P4_CONFIG_KEY_WAIT_TIMEOUT_MS` unless the
  command defines its own); on a headless board commands fall back to a timed
  path instead of stalling. Serial keys need Enter (line-buffered UART); USB
  and on-screen keyboards deliver raw keys; serial Ctrl+C is a foreground
  break (`abort_cancels` surfaces poll it every 100 ms).
- When a screen is static (same fields every run), declare it once as a
  `.FRM` file instead of hand-rolling the verbs — see §13.
- **Event service:** `net sub <filter>` listens on the shared MQTT session;
  `net onmsg <line...>` runs one batch line per arrival with `$NET_TOPIC` /
  `$NET_LEN` set (the payload itself comes from `net msg`, which is
  redirectable). Like the `alarm` `/run:` hook, the hook fires on the
  command worker — keep it short, queue work with files/`db`, and never
  block on keys or modals inside it. `net pub` journals while offline and
  flushes on reconnect, so a hook script can answer with `net pub` safely.

---

## 13. Declarative screens (`.FRM` files — no hand-rolled modals)

A `.FRM` file is one screen as flat `KEY=VALUE` lines (the same shape as
`APPS/<APP>.APPINFO`). `screen run <file>` renders it through the existing
`dialog` / `list` / `ask` / `form` / `menu` / `browse` / `view` / `hexview` /
`image show` verbs — one implementation per
surface, the file only declares. Results land in the same environment
variables with the same ERRORLEVEL contract as the verbs.
`screen info <file>` describes a screen without showing UI. A multi-screen
app is a batch file: several `screen run` calls branched with
`if errorlevel` / `goto`, exactly like hand-rolled modal sequences.

```ini
title=Network setup
type=form
timeout=60
field0=SSID=text:SSID
field1=Password=password:PASS
field2=DHCP=check:DHCP
```

| Key | Meaning |
|-----|---------|
| `type=` | Required: `dialog` `list` `ask` `form` `menu` `browse` `view` `hexview` `image`. |
| `title=` | Screen title (required except `menu`, which prints its own; `browse`/`view`/`hexview`/`image` keep the verbs' own titles). |
| `timeout=` | Seconds; the surface auto-cancels (same `/t:` semantics). |
| `message=` | `dialog` body (required). |
| `buttons=` | `dialog` buttons as `A|B` (1–2; default `OK`). |
| `items=` | `list`/`menu` entries as `a|b|c` (required, up to 32). |
| `var=` | `list`/`ask`/`browse` result variable (`ask` defaults to `ASK_RESULT`, `browse` to `BROWSE_RESULT`). |
| `prompt=` `default=` | `ask` prompt (required) and default text. |
| `password=` | `ask` hides input when `1`/`yes`/`true`/`on`. |
| `field0..field11=` | `form` fields as `Label=type[:arg]:VAR` (`text`/`password`/`check`/`select` with `a|b|c` / `range` with `min-max`; at least one required). |
| `start=` | `browse` initial directory (default: current directory). |
| `file=` | `view`/`hexview`/`image` file to show (required). |
| `raw=` | `view` skips the Markdown render when `1`/`yes`/`true`/`on`. |

```ini
title=Pick a document
type=browse
timeout=60
start=sd:/DOCS
var=CHOICE
```

```bat
screen run SETUP.FRM
if errorlevel 255 goto cancelled
echo SSID=%SSID% DHCP=%DHCP%
```

### 13.1 Multi-screen flows (`.FLOW` files)

When an app is a chain of screens, `screen flow <file.flow>` runs a
**declarative navigation graph** so you do not hand-write a `goto` web. A
flow is one flat `KEY=VALUE` file (the same INI shape) whose nodes point at
existing `.FRM` files — the flow only routes; the batch file that invoked it
acts on the collected variables and the final ERRORLEVEL.

```ini
flow.start=welcome
flow.title=Network setup

welcome.screen=WELCOME.FRM
welcome.*=menu

menu.screen=MENU.FRM
menu.var=MENUCHOICE
menu.err:1=wifi
menu.err:2=about
menu.*=end

wifi.screen=WIFI.FRM
wifi.*=menu
about.screen=ABOUT.FRM
about.*=menu
```

| Key | Meaning |
|-----|---------|
| `flow.start=` | Required entry step id. |
| `flow.title=` | Optional flow title (shown by `screen info`). |
| `<id>.screen=` | The `.FRM` file the step shows (required per step). |
| `<id>.var=` | Optional env var whose value the `val:` rules match. |
| `<id>.err:<n>=<target>` | Rule: screen ERRORLEVEL equals `n`. |
| `<id>.val:<text>=<target>` | Rule: the step's `var` equals `text` (case-insensitive). |
| `<id>.*=<target>` | Fallback rule (always matches). |

- Rules are evaluated **in file order; first match wins**. A target is another
  step id, or `end`/`exit` (stop; ERRORLEVEL = the last screen's).
- A step with no matching rule ends the flow. Rules with an empty `err:`/
  `val:` never match.
- Step ids are `[A-Za-z0-9_-]+` (no dots); `flow`, `end`, and `exit` are
  reserved.
- `screen flow` prints one muted `flow: <id>` line per step (a trace, and what
  the harness asserts). Stops at `P4_CONFIG_SCREEN_FLOW_ITER_MAX` transitions
  with ERRORLEVEL 1, honors the foreground break (`^C`), and refuses an
  ill-formed graph (missing `flow.start`, unknown step/target, unknown rule
  token) before showing anything.
- `screen info <file.flow>` lists the steps and rules; `screen run` on a flow
  refuses and points at `screen flow`.
- Batch-only in practice: screens are modal, so the flow blocks the worker
  like any `screen run`. Dynamic screen text is not expanded — a `.FRM`'s
  values are literal.

```bat
screen flow SETUP.FLOW
echo last screen errorlevel %ERRORLEVEL%
echo collected SSID=%SSID% MODE=%MODE%
```

## 14. Persistent state, settings, temp files

All state lives on the SD card (atomic temp+rename writes, free-space
prechecks, partial-file cleanup):

- `ini <list|get|set|del|load|save> <file> [key] [value]` — any `KEY=VALUE`
  file; `appconfig <app> ...` — the app's own `sd:/APPS/<APP>.INI`;
  `temp [new [ext] | clean]` — `sd:/tmp` scratch files.
- `alias` / `unalias` (prompt-only expansion, never in batch files;
  `alias /save` → `sd:/ALIASES.BAT`, auto-run at boot), `bind F1..F12`
  (`sd:/BIND.BAT`), `macro record|stop|play|status`.
- `config` is the only runtime writer of CONFIG.SYS (brightness, rotation,
  volume, prompt, Wi-Fi autoconnect, display timeout, OSK/header prefs);
  `history /save|/load` persists recall.

---

## 15. Files, data, and guardrails (what apps may assume)

- DOS verbs with wildcards: `cd dir copy move del ren md rd type write
  append touch attrib label tree xcopy` (full DOS 6.x switch set), `find`
  (text `/I /N /C /V` + discovery `/NAME: /SIZE: /NEWER: /OLDER: /DIRS /B`
  with `N-M`/`N-`/`-M`/`N` size ranges — never bare `>`/`<`, they redirect),
  `findstr`, `more` (`Q` quits), `fc`, `comp`, `sort` (all set ERRORLEVEL
  0/1/2 for `if errorlevel` and `&&`/`||`).
- Every write prechecks free space (in-place overwrites credited),
  refuses self-copy, and removes partial destinations on failure. Use
  `shell_fs_copy_file()` semantics via the verbs — never hand-roll loops.
- `del`/`erase` and `rd /s` recycle into hidden `.trash` (recover with
  `undelete`/`restore`, manage with `trash list|info|restore|purge|empty`);
  `/p`/`/f` delete permanently. Recursive/volume-destructive ops demand the
  exact confirmation word and refuse headless.
- Records: `db` (Palm-OS-style `k=v;k=v` payloads, `/field:` `/sort:`),
  `csv rows|cols|cell|eval` (`=EXPR` via `calc`, `R<row>C<col>` refs),
  `export`/`import` (`csv|json|txt`, plus `vcf`/`ics`), `pim get|put`
  (serial PIM sync over PIMX, merge by uid with newer-wins), `archive`/`backup`
  (USTAR `.p4a` + CRC), `crypt lock|unlock` (AES-256-GCM/PBKDF2, 512-byte
   chunks + `components/swgcm/` software fallback, zeroed secrets, `/p:` masked),
   `alarm`/`cal` (persisted events + `/run:` batch hook), `timer`/`stopwatch`, `gfind` (global find over db + alarms, plus an
  opt-in `/files` text scan, with secret/conceal
  policy), `crc32`, `asset`, `pkg` (CRC-verified `PKGS/<APP>/` bundles;
  install verifies before copying, remove trashes).
- Paths: always resolve user input (cwd-relative, `.`/`..` collapsing);
  never pass raw arguments to `fopen`. Keep one heap block per recursion
  level on the 28 KiB worker stack; never a line-sized stack local (see §17).

---

## 16. Display, TUI, graphics, audio (game kit)

- **TUI grid** (`draw`, `tui`, `color`, `locate`, `anchor`, `link`): a logical
  100×30 cell buffer mapped onto the live transcript region (rotation- and
  keyboard-aware; never pixels). Verbs: `box` (single/double/rounded + title
  + nested window stack), `line`, `fill`, `text`, `bar`, `table`, `list`,
  `window`, `cursor`, `hold` (coalesce flushes), `alt-screen`, `save`,
  `restore`, `close`, `refresh`, `fullscreen`, plus `run`
  (`draw run <x> <y> <text> [/fg COLOR] [/bg COLOR]`) and `sprite`
  (`draw sprite <x> <y> <w> <h> [checker|ramp]`). `tui frame
  status|diff|flush|reset`, `tui focus <name|next|prev>`, `tui layout
  <row|column|grid> ...`, `tui scroll <name> <viewport> <content> [delta]`
  and `tui route <key>` drive the ONE double-buffered cell frame and the
  shared focus/layout/scroll/event seams. `tui stats` reports frame
  pacing. Refused in `start` background jobs and while a gfx canvas is open
  (read-only `plot status` / text-only `plot table` excepted).
- **Hyperlinks** (`link <label> <command...>`, `link list`, `link open <n>`):
  batch apps publish tap-confirm actions in SH_LINK style (bright cyan +
  underline, OSC 8 target for serial terminals). First tap previews the
  target, second tap runs it; `link open` runs synchronously. Regions share
  the 32-slot table with `anchor` and clear on `cls`.
- **GFX canvas** (`gfx ...`, exclusive RGB565 `lv_canvas` + one `gfx show`
  present per frame; never blocking I/O inside a frame loop):
  `init <w> <h>` (≤320×240) / `close` / `status` / `stats` / `clear` /
  `pixel` / `line` / `rect` / `circle` / `hline` / `vline` / `triangle` /
  `ellipse` / `lineaa` / `circleaa` / `rectaa` / `gradient` / `polygon` /
  `fill` / `text` (8×8 bitmap font) / `show` /
  `image <bmp> [x y [w h]]` / `load <slot> <bmp>` (8 slots, max 64x64) /
  `blit <slot> <x> <y> [transparent]` / **`blitmany <slot> [/s:N] [/r:deg]
  [/a:<cols>,<cw>,<ch>] <x1> <y1> [<x2> <y2> ...] [transparent]`** (one command
  stamps up to `P4_CONFIG_GFX_BLITMANY_MAX` = 64 positions — a whole formation
  per line; `/s:1..4` upscales every stamp, `/r:0|90|180|270` rotates clockwise
  first, `/a:` treats the sprite as a sheet of `<cols>` cells of `<cw>x<ch>`
  and the x/y pairs as sheet indices; `/a:` cannot be combined with `/r:`;
  refused when the transformed sprite exceeds the canvas) /
  `composite <slot> <x> <y> <alpha 0..256> [transparent]` (alpha-blend a
  loaded sprite as a translucent layer) / `free` / `slots` / `save`. Close any
  `draw` surface before `gfx init` (a canvas and TUI never compose).
- **Plot** (`plot func|polar|para|data|bar|table|line|point|axes|...`):
  world-coordinate graphs onto canvas or TUI through one shared viewport;
  function sampling binds `calc` over `X`/`T` (restored afterwards). Canvas
  plots never auto-show (compose, then one `gfx show`).
- **Images:** one 24/32-bit BI_RGB decoder; `.bmp`/`.dib` route by
  `filetype`; `view`/`open` (fullscreen viewer), `draw image` (16-color
  glyph ramp), `gfx image` (canvas blit), `image info` (scriptable WxH/bpp).
  Bounded by `P4_CONFIG_IMAGE_MAX_BYTES`.
- **Game-loop pattern** (the migrated `GFXTOOL.BAT` `-DEMO-BOUNCE` leg): `gfx init` once → per frame
  (`set /a` physics in array slots → `gfx clear` → `gfx blitmany` the
  formation → ONE `gfx show`) → `gfx stats` after. Mid-loop `screenshot`
  freezes the loop for seconds — capture once after.
- **Audio:** `beep`, `tone <freq> [ms]`, `wavplay <file>`
  (16-bit PCM mono/stereo 22050/44100 Hz), `audio status|stop|diag`,
  `audio output [auto|speaker|headphones] [/b] [/v:NAME]`,
  `mic level [ms]`, `mic hear <freq> [ms]`, `mic audit [freq]`, `mic selftest`,
  `volume <0-100>`. Single background slot (`audio stop` cuts it); batch
  files never block. First `tone` after boot logs a benign `i2s_common`
  error while still playing (managed-codec open path). Jack-aware scripts
  read the route with `audio output /b` or `/v:ROUTE` (route is `speaker` on
  boards without a jack); `audio output headphones` mutes the speaker amp
  where one exists.
- **Idle/power:** `power idle`, `sleep`, `deepsleep` (timer/GPIO wake —
  touch wake is honestly unavailable), `shutdown`/`poweroff` (PMIC cut on
  Tab5, deep sleep on reference). New input sources must notify activity so
  the idle clock resets; idle-off toggles only the backlight.

---

## 17. App packaging, distribution, testing

- `pkg list|info|verify|check|install <app> [/signed] [/force]|remove <app>|purge <app>|outdated`
  over `PKGS/<APP>/` bundles (`APPINFO` + `.ASSETS` manifests + payloads).
  Install CRC-checks everything before touching installed files and can refuse on a
  bad/missing signature, a downgrade (without `/force`), a `requires=` miss,
  or a `min_fw=` gap; remove recycles but keeps app data (with a `purge`
  hint), `purge` deletes it, `outdated` flags staged newer bundles.
  `pkg key ...` manages the trusted key; sign bundles host-side with
  `tools/pkg_sign.py`.
- **App registration (no registry):** optional APPINFO keys make apps behave —
  `handles=` (extensions for `assoc`/`open`), `setup=` (entrypoint for
  `launch <APP> /setup`), `autostart=`/`alias=` (install hints for
  `startup add` / `alias`), `data=` (uninstall manifest for `pkg purge`),
  `requires=`/`min_fw=` (install gates). Associations live in `sd:/ASSOC.INI`
  (`assoc [.ext[=app]]`, `ftype [app]`); boot apps in `sd:/STARTUP.INI`
  (`startup add|remove|list`, run after AUTOEXEC.BAT, unsupervised —
  supervised TSRs stay in SERVICES.INI). See [`ABI.md`](ABI.md) §3 and
  [`command.md`](command.md) (`assoc`/`startup` sections).
- Hybrid apps (`type=hybrid`) run a `.BAT` shim into a linked C `entry=`;
  native-only payloads are verified data (no SD execution — MCUs have no
  `dlopen`). See [`ABI.md`](ABI.md) and `docs/native_packaging.md`.
  `tools/newapp.py` scaffolds an `applib` component from `samples/whoami/`.
- **Test your app:** `python tools/p4test_run.py <COM> --only s06_batch`
  (120+ language checks) and `--only s14_apps` (reference apps, incl. the
  `appdiff` golden gate — app transcript output must stay byte-stable).
  New language coverage belongs in `tools/suites/s06_batch.py` plus the
  on-board Unity pure-helper tests (`test/main/test_*.c`, run with
  `python tools/unit_run.py <COM>`). A hardware-free pre-gate,
  `python tools/host_batch_run.py --check`, also runs the real `HELLO.BAT`
  fixture through the real interpreter with a POSIX fixture root; it covers a
  small verb subset and never signs off hardware (`harness.md` §2.2).
- **Background loops:** compute-only `while`/`for /L` bodies run fine under
  `start` (own batch context per worker; `taskkill` stops them cooperatively
  — `delay: stopped`). Display verbs refuse there by design (one shared
  canvas/TUI writer): poll sensors, log to `db`, or crunch arrays in the
  background; keep every pixel foreground. `start /wait` joins (returns the
  job's errorlevel), `start /t:secs` auto-kills, bare `start` lists the pool
  (`bg0`..`bgN`, `P4_CONFIG_BG_TASKS` slots), `start /b` emits machine rows
  (`bgN|state|exit|prio|cpu|stack|ovl|himem|line`) for scripts.
- **Task manager:** `suspend <job>` freezes a pool job (deadlines pause,
  held mutexes stay held), `resume <job>` thaws it, `nice <job> <1..3|+n|-n>`
  (`renice` alias) moves its priority inside
  `P4_CONFIG_TMGR_PRIO_MIN/MAX` (pool workers run at +2). `taskkill` wakes a
  suspended job so the stop applies at once. Pool slots only — system tasks
  stay untouchable. The `tmgr_exit`, `tmgr_svc_restart`, and `tmgr_pool_full`
  events let batch code rendezvous instead of polling (`wait tmgr_exit`).
  Reference: `apps/taskmgr/TASKMGR.BAT` (pool/services/events dashboard;
  `taskmgr` verb opens it).
- **Resident services:** `service install <name> <line> [/restart] [/noauto]`
  persists a background line in `sd:/SERVICES.INI`; the supervisor re-starts
  `/restart` services whose jobs die unexpectedly (`taskkill` counts —
  `service stop` is the off switch), bounded per boot, and re-starts autostart
  entries after AUTOEXEC.BAT. `service list|start|stop|remove` manage them.
  Reference: `SVC.BAT` (companion service), `MOODSVC.BAT` (headless heap
  sampler feeding `MOODLAST.INI`), `MEMLOG.BAT` (bounded CSV log).
- **Shared routines and the feature probe:** `APPLIB.BAT` is deployed with the
  apps and called as `gosub APPLIB.BAT::probe`. The probe is opt-in with
  `P4_APP_FEATURES=1`; when set it runs the locale formatter, `js eval`, the
  `browser` usage path and `httpget /cookie`, emitting `[M-FEAT-*]` markers.
  When unset it returns immediately, so the normal app transcript and pace are
  unchanged. `APPLIB.BAT` uses `call :label` internally (same file) and is a
  working example of a shared library beyond the Companion's `LIB.BAT`.
- **Browser showcase:** `apps/browser/BROWSER.BAT` opens `sd:/WEB/INDEX.HTML`
  offline through the `browser app` modal (the one web front door; it replaces
  the retired `WEB.BAT`). `apps/website/` holds the page; `apps/app_manifest.py`
  deploys the `WEB/` site alongside the `.BAT` and `.APPINFO` files. `CHAT.BAT`
  is the board-to-board chat menu over `chat host/peer/send/poll/status`.
- **Job coordination:** `lock <name> [/t:secs]` / `unlock <name>` (named
  mutexes, auto-released at job exit), `signal <name>` / `wait <name> [/t:secs]`
  (sticky events, one signal wakes one waiter). A job's `set` writes go to a
  private overlay (freed at exit — no leaks into the foreground); `himem`
  blocks are owner-tracked and quota-capped the same way. Nothing a job
  allocates outlives it.

---

## 18. Budgets and prohibitions (read before clever ideas)

- **Stacks:** the worker task is 28 KiB (`P4_CONFIG_COMMAND_TASK_STACK` =
  28672) and `batch → pipeline → batch` is
  recursive — deep app nesting (e.g. `launch`ed batch → `while` → `call` →
  `for`) already runs near the edge, so never add a command/line-sized
  stack local on that path: heap-allocate transient buffers (the
  expansion/chain/frame/line buffers and the `launch` path buffers all
  are). The checker task (`alarm`) keeps 8 KB for `snprintf` frames.
- **Heap:** internal DMA RAM is scarce (PSRAM is not DMA here). Large
  buffers prefer PSRAM with internal fallback (`applib` policy: ≥512 B →
  PSRAM first). SD reads never DMA into PSRAM (bounce through internal).
- **Transcript:** up to 64 KB; per-line repaint is O(transcript) — skipped
  while hidden (canvas/TUI/app covers it) with one repaint on reveal.
  `draw hold` coalesces TUI flushes; `for`/`while` defer repaints per loop.
- **Never:** a second dispatcher or dispatch table; reaching past the ops
  tables (`shell_command_ops_t`, `batch_command_ops_t`, `applib_*_ops_t`);
  `shell_bridge_*` trampolines; including `command.h`/`batch.h`/`networking.h`
  from below the layer; a second BMP parser or CRC-32; hardcoded tunables
  (new literal → `P4_CONFIG_*` + YAML twin); private modal loops (new
  surfaces are `modal_surface_t`); unbounded key waits; `portMAX_DELAY`
  modal waits without `abort_cancels`.
- **DOS-shape rule:** new language surface must look like DOS/BASIC
  (`for /L`, `%VAR:~%`, `INSTR`, `blitmany`, `switch`, `!VAR!`) and reuse the
  existing engines (set/a evaluator, calc parser, substitution runner, BMP
  decoder, modal verbs). Nothing is removed: every addition is a new switch,
  function, or verb.

---

## 19. Quick game sketch (arrays + `/L` + `while` + `blitmany`)

```bat
@echo off
rem --- init a 4-alien formation in array slots
for /L %%i in (0,1,3) do set /a AX[%%i]=%%i*40+20
for /L %%i in (0,1,3) do set /a AY[%%i]=30
gfx init 320 240
set /a frame=0
while frame LSS 200 do call :step
gfx save FORM.BMP
gfx close
exit /b 0

:step
set /a frame=frame+1
gfx clear 0
rem (move + stamp the formation; one blitmany per frame)
set /a AX[0]=AX[0]+2
gfx blitmany 0 %AX[0]% %AY[0]% %AX[1]% %AY[1]% %AX[2]% %AY[2]% %AX[3]% %AY[3]%
gfx show
return 0
```

Notes: `%AX[0]%` in the `blitmany` line expands once per `:step` call (fresh
pipeline pass per `call`), so it tracks the array; the `while` condition
uses bare names (§10.6). Cap frames so the loop always terminates; `delay`
paces it deterministically.
