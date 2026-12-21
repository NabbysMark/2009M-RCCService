# 2009M RCCService

An x86 Windows DLL for render and game-server jobs with the 0.16.11.1 client. This project builds **RCC.dll** only. The client, launcher, game files and Microsoft runtime are separate requirements.

## Build

Use Visual Studio 2022 C++ x86 build tools, the Windows SDK and Microsoft Detours for x86. The tested Detours version is 4.0.1. Set VCPKG_ROOT to your vcpkg directory or set DETOURS_INCLUDE and DETOURS_LIB to the directories containing detours.h and the x86 detours.lib. Set VCVARS to vcvars32.bat if the Visual Studio installation is not detected.

Run `build.bat` from the repository. The binary is written to `out\RCC.dll`. Intermediate files go under `out\obj`. The library uses the Microsoft Visual C++ x86 runtime.

## Compatibility

| Property | Value |
| --- | --- |
| Target | Windows PE32, Intel x86 |
| Module | RCC.dll |
| Stud_PE import name | RccEntry |
| Ordinal | 1 |
| Client version | 0.16.11.1 |

The export has an undecorated name defined in src/RCC.def. It is an import anchor. Initialization happens on process attach. The host must already load RCC.dll as a normal dependency, including for game-server child processes. The DLL does not install itself or modify an executable. The PE export table has been checked. End-to-end operation with Stud_PE has not been tested.

The original unmodified client used during development had SHA-256 `cb6c67421f8c9f06fcb74ffc0973144fd129feb4eab29ec1fb56587c350913d0`. Internal client interfaces are version-specific. Header checks only reject obvious mismatches. Use an isolated test environment with the matching client.

## Runtime

- Set RCC_TOKEN to a private, randomly generated 32 to 128 character ASCII value before the host starts. Without a token the main service stays inactive. Keep the token and logs private.
- Use an interactive Windows desktop with Direct3D 9 and a place open. RCC_HEADLESS=1 hides the renderer window using DWM. The renderer still needs a working viewport.
- Merge the included content files into the client content directory for transparent avatars. Place rendering separately expects prepared models under content/RCCPlaces.
- RCC_GAME_ORIGIN selects the trusted game backend. RCC_PLACE_ORIGIN can specify a separate trusted place origin. Hosted places must also pass the client's trust checks. Use only trusted game content.

## HTTP API

Use `http://127.0.0.1:64989` with `Authorization: Bearer <RCC_TOKEN>`. Send JSON with Content-Length for POST requests.

| Method | Path | Purpose |
| --- | --- | --- |
| GET | /ready | Check renderer readiness |
| POST | /OpenJob | Render a PNG or start a game server |
| POST | /GetJob | Retrieve game job status and recent output |
| POST | /RenewJob | Reset the job lease |
| POST | /CloseJob | Stop a game job |

An avatar request returns a base64 PNG.

```json
{"jobType":"render","renderType":"avatar","width":400,"height":400,"hideSky":true}
```

A game job returns HTTP 202. Poll /GetJob with the jobId to check startup. Replace the example place with an existing local file.

```json
{"jobType":"gameserver","jobId":"example","port":53640,"placeUrl":"rbxasset://Example.rbxl","expirationInSeconds":300}
```

Use a JSON object with jobId for status and close. Include expirationInSeconds for renewal. The control API listens on loopback. Game servers can bind UDP ports on other interfaces, and the legacy client may make external network requests.

## Third-party notices

Microsoft Detours is distributed under the [MIT license](DETOURS-LICENSE.txt). The notice is also embedded in the DLL as resource 103.
