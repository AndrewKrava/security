# Key Pair Sign / Verify Demo

A small standalone Qt 6 / QML app that shows device-bound copy protection using
the machine's own secure hardware. It has two tabs:

**App workflow (local)** — the real copy-protection flow, with local disk acting
as the server (no server, no DB, just keys):

1. **Register** — create the device key (in secure hardware) and save its PUBLIC
   key to a local "server store" folder, as a real server DB would.
2. **Check licence** — sign a fresh random challenge with the device key and
   verify it against the saved public key. Valid only on the registered machine.

A licence check runs automatically at start up, like a shipped app would.

**Manual steps** — the raw crypto, for learning: create a key pair, sign a typed
message, verify it, and **Verify tampered** to watch a check fail. Shows a live
SHA-256, the public key (PEM) and the signature (hex).

## How the copy protection works

The private key is created **inside secure hardware** and can never be read out.
The app only ever gets the **public key** and **signatures**. A licence check
signs a random challenge and the server verifies it with the stored public key.
Copy the app (and the server store) to another machine and the check fails: that
machine's hardware holds a different key, and the original private key cannot be
copied. There is nothing to steal.

This is the same idea on every platform; only the hardware API differs.

## Backends — one interface, one per OS

`CryptoBackend` talks to a single `IKeyBackend`. Exactly one implementation is
compiled, chosen by the target OS — each uses that system's **native** hardware
key store, so there is no shared third-party TPM library to build or ship.

| OS | Backend | Secure hardware | Needs installing |
|---|---|---|---|
| **Linux** | `TpmKeyBackend` | TPM 2.0 via tss2 **ESYS** | `libtss2-dev` |
| **Windows** | `WinTpmKeyBackend` | TPM via **CNG** Platform Crypto Provider | nothing (`ncrypt` is in the Windows SDK) |
| **Android** | `AndroidKeystoreBackend` | **Android Keystore** (TEE / StrongBox) via JNI | nothing (part of the OS) |

If the hardware store cannot be reached, the app shows a red **NO ACCESS** banner
and every action is disabled. Every log line is also printed to the terminal, so
problems are visible when the app is started from a shell.

---

## Linux

### Install the packages (Debian / Ubuntu)

```bash
sudo apt update
sudo apt install build-essential cmake pkg-config libssl-dev libtss2-dev tpm2-tools
```

- `build-essential cmake pkg-config` — compiler and build tools.
- `libssl-dev` — OpenSSL (verifying signatures, building the PEM public key).
- `libtss2-dev` — the TPM stack (`tss2-esys`, `tss2-tctildr`, `tss2-mu`, `tss2-rc`).
- `tpm2-tools` — optional, handy for poking at the TPM from the shell.

Qt 6.8 is **not** an apt package here — install it with the Qt online installer
(the build expects the kit at `~/Qt68/6.8.3/gcc_64`; override with `QT_DIR`).

### TPM access (one time)

The TPM device `/dev/tpmrm0` needs access. The automated way (no group change):

```bash
./setup-tpm-access.sh        # installs a udev "uaccess" rule (uses sudo)
```

This installs a udev rule tagged `uaccess`, so systemd-logind grants the active
login session an ACL on the TPM — no group change, no re-login in the normal
case. `./setup-tpm-access.sh --remove` undoes it. An installer (`.deb` postinst,
RPM `%post`) can drop the same rule and run `udevadm control --reload-rules &&
udevadm trigger`; the app itself never needs root at run time.

### Build & run

```bash
./build.sh                                  # build, then run
./build.sh --rm                             # clean build (wipe build/ first), then run
./build.sh --no-run                         # build only
QT_DIR=/path/to/6.8.3/gcc_64 ./build.sh     # point at a different Qt kit
```

Or by hand (no Qt Creator — just `cmake` + `make`):

```bash
cmake -B build -DCMAKE_PREFIX_PATH=$HOME/Qt68/6.8.3/gcc_64
cmake --build build -j
./build/appKeySignDemo
```

### Deploy (AppImage for another PC)

```bash
./deploy-unix.sh             # needs network (downloads linuxdeploy) + FUSE
```

Output: `KeySignDemo-x86_64.AppImage`. It bundles Qt, OpenSSL and the tss2 TPM
libraries, so it runs on a PC without them installed. That PC still needs a TPM
with access (run `setup-tpm-access.sh` there).

---

## Windows

On Windows the TPM is reached through **CNG** (`ncrypt`, part of the Windows SDK)
— there is **no `tpm2-tss`** to build and **no setup script**. The TPM just has
to be on in the firmware with the Windows TPM service running.

### Install once

1. **Visual Studio 2022** with *Desktop development with C++* (gives MSVC, CMake,
   Ninja and the Windows SDK). Do the steps below in a *x64 Native Tools Command
   Prompt for VS 2022* so `cl.exe` and `ninja` are on PATH.
2. **Qt 6.8 for MSVC** — Qt online installer, e.g. `C:\Qt\6.8.3\msvc2022_64`.
3. **OpenSSL** — `vcpkg install openssl:x64-windows` (used only for verify).

### Build

```powershell
powershell -ExecutionPolicy Bypass -File .\build-win.ps1
# custom paths:
powershell -ExecutionPolicy Bypass -File .\build-win.ps1 `
    -QtDir C:\Qt\6.8.3\msvc2022_64 `
    -OpenSslRoot C:\vcpkg\installed\x64-windows
```

Output: `build\appKeySignDemo.exe`.

### Run

```powershell
.\build-win.ps1 -Run           # build, then launch
```

Or run the exe yourself (Qt's DLLs must be on PATH):

```powershell
$env:PATH = "C:\Qt\6.8.3\msvc2022_64\bin;$env:PATH"
.\build\appKeySignDemo.exe
```

First launch: **Register this device** → **Check licence** → *LICENCE VALID*. A
red **NO TPM ACCESS** banner means the firmware TPM is off or the Windows TPM
service is stopped.

### Deploy (standalone folder for another PC)

```powershell
.\deploy-win.ps1 -Zip
# custom paths:
.\deploy-win.ps1 `
    -ExePath .\build\appKeySignDemo.exe `
    -QtDir C:\Qt\6.8.3\msvc2022_64 `
    -DllDir C:\vcpkg\installed\x64-windows\bin `
    -Zip
```

Runs `windeployqt` (bundles Qt + QML), copies the OpenSSL DLL, and with `-Zip`
makes `deploy-windows\KeySignDemo-x64.zip`. Copy that to another Windows PC and
run `appKeySignDemo.exe` — no Qt or OpenSSL install needed there. `ncrypt.dll` is
part of Windows, so it is **not** bundled.

---

## Android

Android has no TPM; it uses the **Android Keystore**, backed by secure hardware
(the TEE, or the StrongBox secure element on newer phones). The key is generated
inside that hardware, is non-exportable, and is named by an alias.

The real crypto is done in a small Java helper
(`android/src/net/roboneers/keysigndemo/KeySignDemoKeystore.java`) that the C++
`AndroidKeystoreBackend` calls over JNI. CMake adds the helper to the app via
`QT_ANDROID_PACKAGE_SOURCE_DIR`. Nothing extra to install.

Build with the Qt Android kit (Qt Creator or `qt-cmake` + the Android toolchain);
no TPM libraries are involved. Signing uses `SHA256withRSA` (PKCS#1 v1.5), so the
same OpenSSL verify and the same server-side check work unchanged.

Optional hardening: `.setIsStrongBoxBacked(true)` to require the secure element,
`setUserAuthenticationRequired(true)` to require fingerprint/PIN per use, and key
attestation to let the server prove the key is hardware-backed.

---

## The local "server store" (how to see copy protection)

Local disk stands in for the server. The store sits in the app's folder, so it
travels when you copy the program:

```
<app folder>/server_store/device_pub.pem
```

Only the **public** key is written there — the private key stays in hardware.

- First launch → the startup check says **NOT REGISTERED**.
- **Register this device** → the device public key is written to the store.
- **Check licence** → **LICENCE VALID**.

To see the protection: copy the app **and** the `server_store` folder to a second
machine and run **Check licence** there. That machine makes its own key, which
does not match the stored public key → **LICENCE INVALID**.

> Note: a real app also needs a one-time **registration credential** at the
> Register step, to prove to the server the device is allowed to register. This
> demo leaves that out and registers locally.

## How the device key is made

- **Linux (ESYS, no provisioning).** A fixed-template **primary** key is recreated
  under the owner hierarchy (so the same TPM always derives the same primary). A
  **child** RSA-2048 signing key (scheme RSASSA / PKCS#1 v1.5) is created under it;
  its wrapped `device_key.pub` / `device_key.priv` blobs are saved in the app
  folder and can only be loaded by this TPM. (ESYS is used instead of FAPI because
  FAPI insists on *provisioning*, which fails on a TPM already owned by the OS.)
- **Windows (CNG).** `NCryptCreatePersistedKey` makes a non-exportable RSA-2048
  key in the Platform Crypto Provider, stored by name (`KeySignDemo.device`). No
  blob files; Windows keeps the key.
- **Android (Keystore).** `KeyPairGenerator` makes a non-exportable RSA-2048 key
  under an alias (`KeySignDemo.device`). No blob files; the OS keeps the key.

In all three, verifying is a plain OpenSSL check against the exported public key,
exactly what a server would run.

## Headless self-test (Linux)

Check the whole flow without the GUI (register, licence check, a simulated
restart that reloads the saved key, and a manual sign / verify / tampered run):

```bash
KEYSIGN_SELFTEST=1 QT_QPA_PLATFORM=offscreen ./build/appKeySignDemo
```

It prints each step and exits 0 if everything passed, non-zero otherwise.
