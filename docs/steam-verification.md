# Steam client verification

Steam playtime is optional and disabled by default. The Windows helper connects
directly to the installed Steam client. It does not use game copies of
`steam_api64.dll`, download DLLs, or ship Valve binaries.

## Discovery and loading

Registry values identify candidates: HKCU `Software\Valve\Steam\SteamPath`,
then HKLM `Software\Valve\Steam\InstallPath` in the 32-bit and 64-bit views.
Each candidate must pass the complete verification process. A failed candidate
can fall back to the next registered installation. Relative and network paths
are rejected. The helper does not search the executable folder, PATH, game
libraries or its previous API DLL cache.

The helper opens `steamclient64.dll` without write/delete sharing. It resolves
the local path, locks every ancestor directory against renames, rejects reparse
points in that resolved chain, and reopens the path to compare file identity.
A registry path through a directory junction is accepted only through its resolved,
locked local target. File reparse points are rejected.

It checks the PE headers for an AMD64 DLL, with a 128 MiB file-size limit.
It performs the same checks for `tier0_s64.dll` and `vstdlib_s64.dll`, requiring
both to resolve into that same directory. All three must pass before any is loaded.

The helper refuses preloaded modules with those names. It preloads the two
verified dependencies by absolute path, then loads the client. Each load permits
only System32 dependency searches; the verified dependencies are already loaded.
An unexpected non-system import therefore fails instead of searching the Steam
folder, current directory or PATH. Default DLL searches in the helper also use
System32. Modules and locks remain alive until helper process exit.

## Signature policy

Native `WinVerifyTrust` applies Windows Authenticode policy to each locked file.
Only a zero result succeeds. It checks certificate-chain revocation excluding
the root, permits Windows network retrieval, disables MD2/MD4, and shows no UI.
Normal Authenticode timestamp handling applies.

The signing certificate must also match a SHA-256 certificate fingerprint in
[steam_publishers.h](../platforms/windows/steam_publishers.h). The fingerprint
comes from the signer associated with the successful trust result. A subject
string saying "Valve", an arbitrary trusted publisher, an export name, and a
version resource are not sufficient. There is no runtime verification bypass.

Network or certificate-store failures disable tracking. The helper's 15-second
startup deadline bounds certificate checks as well as discovery and connection.
Offline use succeeds only when Windows can establish the required trust from
available information. The game never waits for verification.

The approved certificate was checked against all three files from the installed
Steam client on 2026-12-03:

- Subject: `CN=Valve Corp., O=Valve Corp., L=Bellevue, S=Washington, C=US`.
- Certificate SHA-256:
  `5deda6f94aca5d9c8222251451631d54fb5f4892f6850e750b427f3aad0bbef8`.
- Certificate SHA-1 identification thumbprint:
  `ECFF2F423B725E9F2C3BAEAAB28A13BE6A2FBCBF`.
- Tested client file version: `11.23.65.88`.
- Tested file SHA-256 values:
  `steamclient64.dll`: `669fa08e259277fbf5a1dfe15ce88afe734e89151194304b44d92f418dcc985b`;
  `tier0_s64.dll`: `d52dab31d164fccae9f8b4e7e68cfbe1ccd3b9ec2db69b8225de412e46236c07`;
  `vstdlib_s64.dll`: `d1b604121cc8aea3ad49e60a9ed861e8afdee873d4ac3ba509bbec7e5b9f18ab`.

File hashes above record provenance; they are not runtime allowlist entries.
Steam updates signed with the same approved certificate can pass verification.
A new signing certificate requires maintainer review and an allowlist update.
An update writing to one of the files prevents acquisition of the read lock,
so tracking is disabled for that attempt.

## Client interface and lifetime

The handwritten adapter uses four exports and nine methods across
`SteamClient020`, `STEAMAPPS_INTERFACE_VERSION008`, and `SteamUtils010`.
Declarations were checked against Valve's
[Proton SDK 1.50 headers](https://github.com/ValveSoftware/Proton/tree/proton_11.0/lsteamclient/steamworks_sdk_150)
and [client bridge](https://github.com/ValveSoftware/Proton/blob/proton_11.0/lsteamclient/steamclient_main.c).
This direct interface can require compatibility updates when Steam changes.

The helper checks App ID 230330 and FFXI ownership, drains and frees callbacks,
and releases its user and pipe on shutdown. Callback draining is bounded per
iteration so a flood cannot prevent checking the stop event. Steam disconnect
and shutdown callbacks disable tracking for the rest of the session.

Only the helper loads Steam DLLs and sets Steam App ID environment variables.
The parent monitors startup and callback heartbeats. A Windows job terminates
the helper when the host exits or crashes. A stop event allows normal shutdown.
Only the parent wait handle, stop event, shared status mapping, and standard I/O
handles are inherited; the job handle is not inherited. Startup, callback and
shutdown deadlines are 15 seconds, five seconds and two seconds respectively.

This is verification and crash isolation, not a security sandbox. Windows, the
host, the approved Valve code and the Steam installation remain trusted.
Steam may dynamically load its own additional components; this verifier does
not authenticate the entire installation. It does not defend against an attacker
who already controls the user's processes or can replace the mod itself.

## Validation and maintenance

`python tests/tools/steam_test.py -v` exercises discovery, Unicode and junction
paths, all-files-before-load verification, architecture rejection, missing imports
and interfaces, ownership rejection, callbacks, locked files and directories,
update conflicts, parent death, crashes and bounded hangs.

On 2026-12-03, all 30 tests passed, repository lint passed, and the MinGW host64
build succeeded. A 130-second probe through that host's production helper raised
saved FFXI playtime from 980 to 982 minutes and exited cleanly. Module inspection
confirmed the three installed client DLLs and no loaded `steam_api64.dll`.

Fixture runners link a separate hash-based trust implementation. Production
builds contain no fixture policy or runtime bypass. Native trust tests reject
unsigned fixtures and a valid non-Valve publisher. The latter uses the running
Python executable by default; `XI_STEAM_TEST_OTHER_SIGNED` can select another
embedded Authenticode-signed non-Valve file for that test.

For a new publisher certificate, obtain files from a legitimate Steam client
installation, verify Windows trust and Valve identity, record provenance here,
then add the certificate SHA-256 fingerprint. Remove revoked or compromised
pins. Run the tests, build host64 and run a real `--steam-probe` before release.
A stable release also needs full gameplay and broader Steam-version testing.
Wine/Proton and native Linux remain untested.
