# M4 — Login Keychain

M3 ended with a blocking authorization failure: every Office launch asked authd
for `system.keychain.create.loginkc`, authd looked for a SecurityAgent that
Darling does not have, and the request failed with `errAuthorizationInternal`
(−25293). M4 removes the reason for that request.

## What macOS does, and what Darling was missing

On macOS, `loginwindow` performs the keychain session login at user login, before
any user application starts: it creates `~/Library/Keychains/login.keychain-db`
with the login password when it is missing, adds it to the search list, makes it
the default when there is no usable default, and unlocks it. Darling has no login
window, so Security.framework carries a fallback:
`StorageManager::sessionLoginOnFirstUse()` (commit `3f863c0b`, already present in
M2/M3) does the same with an empty password for the **first unsandboxed** process
of the session that asks for the default keychain, the login keychain or the
search list.

Office's applications are sandboxed — `codesign -d --entitlements` on
`Microsoft Word.app` shows `com.apple.security.app-sandbox = true` — and the
fallback deliberately skips sandboxed processes (`isAppSandboxed()` in
`StorageManager.cpp`). So the first Office process found no default keychain, took
the interactive path (`StorageManager::defaultKeychainUI` →
`makeLoginAuthUI`), and that path asks authd for the keychain-creation right,
which needs the SecurityAgent UI to collect a password.

Evidence from M3 (`dprefix-m3/var/log/authd.log`, 93 occurrences):

```
authd: Process /Applications/Microsoft Word.app (PID 54) evaluates 1 rights with flags 3 (engine 9):
       ( system.keychain.create.loginkc )
authd: failed to lookup service with name "com.apple.security.agent.login"
authd: Error creating mechanism agent (engine 9)
authd: Evaluate returned 4294907288, returning errAuthorizationInternal (engine 9)
authd: copy_rights: authorization failed
authd: MacOS error: -25293
```

## The fix: do the session login at container start, as the user

New component `src/loginkeychain/` in Darling:

| File | Role |
|---|---|
| `darling-login-keychain.c` | asks Security.framework for the default keychain and, if it is locked, unlocks it with the empty password |
| `org.darlinghq.loginkeychain.plist` | a `LaunchAgent` with `LimitLoadToSessionType = Background`, `RunAtLoad = true` |
| `CMakeLists.txt` | builds and installs both |

Why this placement:

- It is a **LaunchAgent**, so launchd runs it as the prefix user (uid 1000 in the
  prefix), not as root — a login keychain belongs to a user session, and the tool
  refuses to run as root for that reason.
- `RunAtLoad` and the `Background` session type make launchd start it with the
  other agents when the container comes up, i.e. **before** any application. M3
  showed launchd loads `System/Library/LaunchAgents` right after the daemons
  (`launchctl load -S Aqua -D all` in `core.c`).
- It only calls `SecKeychainCopyDefault()`; the work is the existing, reviewed
  `sessionLoginOnFirstUse()` path. Nothing about authorization, entitlements or
  sandboxing is relaxed: the tool is unsandboxed, so the fallback applies to it
  exactly as it would to `security(1)`.
- `SecKeychainGetStatus()` + `SecKeychainUnlock(keychain, 0, NULL, false)` cover
  the case where the keychain exists but is still locked. A keychain the user has
  given a password stays locked (the unlock fails and the tool logs it); it never
  forces a lock open.
- It writes `/var/log/darling-login-keychain.log` and `.err.log`, so a container
  start can be checked afterwards.

`storageManager`'s own comment says the fallback exists for "the first process of
a session that needs the default keychain"; M4 makes that process the agent that
macOS would have had.

## Result

| Observation | M3 | M4 |
|---|---|---|
| `~/Library/Keychains/login.keychain-db` after container start | absent | present, mode 0600 |
| Default keychain | none until an unsandboxed tool asked | `login.keychain-db`, created by the agent |
| authd `system.keychain.create.loginkc` evaluations per Office launch | 93 in one Word run | **0** |
| authd `com.apple.security.agent.login` lookups | every evaluation | **0** |
| `errAuthorizationInternal` / `-25293` | every launch | **0** |

Evidence:

- `logs/m4/launchctl-list.txt` — `org.darlinghq.loginkeychain` is loaded.
- `logs/m4/boot-agent.txt` — a fresh prefix start; the keychain exists afterwards.
- `logs/m4/run-keychain.txt` — the guest test below.
- `dprefix-m4/var/log/libtrace_messages.log`, the `KCLogin` lines, now name the
  agent instead of an Office process:
  `[darling-login-keychain (6)]: Creating login keychain
  /Users/mf/Library/Keychains/login.keychain` → `Login keychain created successfully`.
- After a full Word run with the agent in place, `dprefix-m4/var/log/authd.log`
  contains no `security.agent.login` and no `create.loginkeychain` line at all.

## Guest tests

`tests/m4/keychain_test.c` (run by `tests/run_m4.sh` as `runtime_keychain`):

| Check | Result |
|---|---|
| `SecKeychainCopyDefault` succeeds | PASS |
| The default keychain is the user's `login.keychain` | PASS |
| The login keychain is unlocked | PASS |
| `SecItemAdd` (the `SecItemAdd_osx` path Office uses) succeeds | PASS |
| A duplicate `SecItemAdd` returns `errSecDuplicateItem` | PASS |
| `SecItemCopyMatching` returns the stored value | PASS |
| `SecItemUpdate` succeeds and the new value is read back | PASS |
| `SecItemDelete` succeeds and the item is then `errSecItemNotFound` | PASS |
| A forked child process reads an item the parent added | PASS |

`tests/run_m4.sh` also checks persistence **across container restarts**
(`keychain_persistence`): one container writes a generic password, the container is
shut down, a new one reads it back — PASS (`logs/m4/kc-persist-write.txt`,
`logs/m4/kc-persist-read.txt`).

## What is deliberately not done

- No unconditional allow of `system.keychain.create.loginkc` or of
  `AuthorizationCreate`: authd's rules are untouched. The right is simply no
  longer needed, because the keychain now exists before an application asks.
- No SecurityAgent stub: nothing answers `com.apple.security.agent.login`, so a
  genuine interactive prompt still fails loudly rather than pretending to succeed.
- A keychain with a password is never silently unlocked.
