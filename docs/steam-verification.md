# Steam DLL verification

Steam playtime is optional and disabled by default. The Windows helper only loads
files whose complete SHA-256 digest matches `platforms/windows/steam_hashes.h`.
An exported function name, file name, version string, or installation folder is
not proof of authenticity. Explicit DLL paths follow the same verification rules.

## Approved files

These x64 files were checked on 2026-12-02 with `Get-AuthenticodeSignature`.
Both returned `Valid`, with signer subject
`CN=Valve Corp., O=Valve Corp., L=Bellevue, S=Washington, C=US` and certificate
thumbprint `935767D66FAD4AD2D1F03A095C49370DC74DF607`.
Both passed connection, FFXI ownership, callback, and shutdown probes.

| File version | Installed source | SHA-256 |
| --- | --- | --- |
| 07.96.00.44 | Balatro | `a3ccbe0f56e4af7a06a1279bc5b45bf4893caa67e5467cb5df3b3f681fb850c0` |
| 07.40.51.27 | Skyrim Special Edition | `1db3fd414039d3e5815a5721925dd2e0a3a9f2549603c6cab7c49b84966a1af3` |

The runtime verifies exact bytes against these pins. It does not perform online
certificate checks, accept other signed versions automatically, or trust a signer
name supplied by an unverified file. Certificate revocation and new DLL versions
require maintainer review and an allowlist update.

## Loading and storage

Discovery reads candidate files without executing them. The chosen file is copied
to `%LOCALAPPDATA%\xi-on-anything\steam\<sha256>\steam_api64.dll` and reverified.
Existing cache files are never overwritten. Invalid cache entries disable that
selection; remove the affected cached file while the host is stopped to retry.

The helper holds a read handle that denies writes and deletion, locks the resolved
local directory chain against renames, and checks file identity after acquiring
those locks. It keeps the locks until the DLL is unloaded. Dependencies loaded by
Windows for this DLL are restricted to System32. UNC paths are not accepted.

Only the helper loads Steam DLLs or sets Steam App ID environment variables.
The parent monitors startup and callback heartbeats. A Windows job terminates the
helper when the host exits or crashes; a stop event allows normal shutdown first.
Only the parent wait handle, stop event, shared status mapping, and standard I/O
handles are inherited. The job handle is not inherited.

This provides byte verification and crash isolation, not a security sandbox.
The helper runs as the current user. Windows, the Steam client, the host executable,
and the approved Valve binaries remain trusted. It does not protect against an
attacker who already controls the user's processes or can replace the mod itself.

## Updating the allowlist

1. Obtain the DLL from a legitimate installed Steam game or Valve's official SDK.
2. Validate Authenticode trust and the Valve publisher identity using the Windows
   trust tools. Do not approve an unsigned file or rely on its version resources.
3. Record the full SHA-256 digest, source, version, and verification date here.
4. Test connection, ownership rejection, callbacks, and shutdown with the DLL.
   Run `python tests/tools/steam_test.py -v` with `LLVM_MINGW` set, then build the
   Windows host and test a full game session before a stable release.
5. Add the hash in preference order. Remove pins if a version is revoked or found
   unsafe. Do not add DLL binaries or a runtime verification bypass.

The tests compile a separate fixture allowlist for fake DLLs. They also build the
production verifier and assert that those fake DLLs never reach their entry point.
Tests do not connect to Steam or add playtime.
