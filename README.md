# 2009M RCCService

An x86 Windows DLL for render and game-server jobs with the 0.16.11.1 client. This project builds **RCC.dll** only. The compatible client, content files and Microsoft runtime are separate requirements.

This RCCService requires this build: [Download the client from Google Drive](https://drive.google.com/drive/folders/1f3ZRoc7Ieq-kOpK9uKkASMGWOjaM_27N)

## Render showcase

| [Avatar](#avatar-render) | [Place](#place-render) | [Model](#model-render) |
| :---: | :---: | :---: |
| [<img src="docs/showcase/avatar.png" width="216" alt="Classic smiling avatar with a blue torso and green legs">](docs/showcase/avatar.png) | [<img src="docs/showcase/place.png" width="384" alt="Thrillville's red roller coaster loops against a cloudy sky">](docs/showcase/place.png) | [<img src="docs/showcase/model.png" width="216" alt="Beacon Bot, a yellow and blue brick robot with a red antenna">](docs/showcase/model.png) |
| Classic avatar · 640 × 640 | Thrillville · 1280 × 720 | Beacon Bot · 400 × 400 |

These are PNGs returned by `POST /OpenJob`. Select an image to open it at full size. The avatar and model have transparent backgrounds.

<details>
<summary>Reproduce these renders</summary>

After [setting up RCC_TOKEN](#set-up-rcc_token), send each JSON object as a separate request. The avatar uses the default appearance.

```json
{"jobType":"render","renderType":"avatar","width":640,"height":640}
```

The place example uses the client's `content/Thrillville.rbxl` file. The place file is separate from this repository.

```json
{"jobType":"render","renderType":"place","placeUrl":"rbxasset://Thrillville.rbxl"}
```

Copy [BeaconBot.rbxm](content/BeaconBot.rbxm) into the client's `content` folder for the model example.

```json
{"jobType":"render","renderType":"model","modelUrl":"rbxasset://BeaconBot.rbxm"}
```

</details>

## NOTICEE!!!!

this is slopcoded by GPT 6.3 Astra testing the capabilities of the newest chatgpt model. Thanks.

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

The export has an undecorated name defined in src/RCC.def. It is an import anchor. Initialization happens on process attach. The host must already load RCC.dll as a normal dependency, including for game-server child processes. The DLL does not install itself or modify an executable. Direct startup, the visible console, automatic token creation and an authenticated avatar render were verified with the supplied import-edited client. The build check accepts the original and file-aligned code section sizes.

The original unmodified client used during development had SHA-256 `cb6c67421f8c9f06fcb74ffc0973144fd129feb4eab29ec1fb56587c350913d0`. Internal client interfaces are version-specific. Header checks only reject obvious mismatches. Use an isolated test environment with the matching client.

## Automatic startup

Once the compatible client loads `RCC.dll` as a dependency, open the client normally. No launcher, PowerShell script or environment variable is required to start the service. Placing the DLL next to an unconfigured executable alone does not load it.

The Windows console supports mouse selection and up to 10,000 lines of scrollback in the classic console host. If selection pauses the display, press Esc to resume it. RCC continues processing jobs and writing the service log. The console keeps the latest 1,024 pending messages and reports any skipped lines.

1. Look for **Initializing Roblox Web Service** and **Service Started on port 64989** in the RCC console.
2. On a plain launch without arguments, RCC requests a blank document if Studio opens without a viewport. If the landing page stays open, press **Ctrl+N**. Use Direct3D 9.
3. Main Studio output appears with a `[Studio]` prefix. Game-server output is tagged by job ID. When the DLL folder is writable, RCC also records output in `RCCService.log` beside the DLL. Keep the log private.

## Set up RCC_TOKEN

RCC automatically generates a random 32-byte API token and saves it with Windows DPAPI for the current Windows user at `%LOCALAPPDATA%\2009M-RCCService\token.dpapi`. It reuses that token on restart. The HTTP API still requires authentication. The token is separate from any Roblox login.

### Send a request using the automatic token

This optional PowerShell example runs **after** the client starts. It reads the saved token under the same Windows account and checks readiness without displaying the token.

```powershell
Add-Type -AssemblyName System.Security
$file = Join-Path $env:LOCALAPPDATA '2009M-RCCService\token.dpapi'
$protected = [IO.File]::ReadAllBytes($file)
$bytes = [Security.Cryptography.ProtectedData]::Unprotect(
    $protected, $null, [Security.Cryptography.DataProtectionScope]::CurrentUser
)
$env:RCC_TOKEN = [Convert]::ToBase64String($bytes)
$headers = @{ Authorization = "Bearer $env:RCC_TOKEN" }
Invoke-RestMethod -Uri 'http://127.0.0.1:64989/ready' -Headers $headers
```

A backend running as the same Windows user can perform the same DPAPI unprotect and base64 conversion directly. Keep the value private. To rotate the saved token, stop RCC, move the protected file to a private backup location and restart the client. Update the backend with the new token.

### Optional backend-supplied token

If your backend already supplies `RCC_TOKEN`, set it before starting the client. A 32–128 character printable ASCII value overrides the saved token for that process. An invalid override stops startup with an error. When using an override, use the same value for requests instead of reading the saved file.

| Symptom | Check |
| --- | --- |
| No console or log | Confirm the supported x86 client actually loads the current DLL and the x86 runtime is installed. |
| Connection refused | Check the startup messages for a port conflict or a token storage failure. |
| HTTP 401 | Confirm both processes use the same token and Windows account, or the same explicit override. |
| HTTP 503 with `waiting for viewport` | Authentication succeeded. Open a Direct3D 9 place and retry. |

## Runtime

- Use an interactive Windows desktop with Direct3D 9 and a place open. RCC_HEADLESS=1 hides the renderer window using DWM. The renderer still needs a working viewport.
- Merge the included content files into the client content directory for transparent avatars. URL-based place and model renders require a writable content/RCCPlaces directory.
- RCC uses the client's `-BaseUrl` argument or the `Settings/BaseUrl` value in `AppSettings.xml` beside the executable. Hosted places must also pass the client's trust checks. Use only trusted game content.

## HTTP API

Use `http://127.0.0.1:64989` with `Authorization: Bearer <RCC_TOKEN>`. Send JSON with Content-Length for POST requests.

| Method | Path | Purpose |
| --- | --- | --- |
| GET | /ready | Check renderer readiness |
| POST | /OpenJob | Render a PNG or start a game server |
| POST | /GetJob | Retrieve game job status and recent output |
| POST | /RenewJob | Reset the job lease |
| POST | /CloseJob | Stop a game job |

### Avatar render

An avatar request returns a base64 PNG.

```json
{"jobType":"render","renderType":"avatar","width":400,"height":400,"hideSky":true}
```

### Model render

Send `POST /OpenJob` with a local XML model under the client content folder or a direct URL on your game backend. Replace the sample path with your own asset.

```json
{
  "jobType": "render",
  "renderType": "model",
  "modelUrl": "rbxasset://Example.rbxm",
  "width": 400,
  "height": 400,
  "hideSky": true
}
```

RCC prepares a temporary model, loads the first object with `game:GetObjects(...)[1]`, parents it to Workspace and renders a base64 PNG. The model and temporary file are removed after the job. The defaults are 400 × 400 and a transparent background. Set `hideSky` to false to retain the sky and skip Thumbnail View. The same dimension and delay limits apply as for place renders.

### Render asset URLs

Place and model URLs use the client's existing backend. No extra environment variables are required. Replace the sample host and IDs below with your own. Local `rbxasset://` files need no backend setup.

```json
{"jobType":"render","renderType":"model","modelUrl":"https://testsite2.roblox.com/asset/?id=42"}
```

```json
{"jobType":"render","renderType":"place","placeUrl":"https://testsite2.roblox.com/asset/?id=123"}
```

RCC reads the client's `-BaseUrl` argument first, then falls back to `Settings/BaseUrl` in the client's `AppSettings.xml`. Use an HTTP or HTTPS origin with an optional port. Restart the client after changing it. The optional game job field `baseUrl` must match this origin. The renderer downloads XML directly using WinHTTP and checks the URL against that backend. Game servers pass place URLs to Studio, which also applies the client's trust checks.

The endpoint must return HTTP 200 with legacy Roblox XML up to 64 MiB. Redirects, cookies, automatic authentication, DTDs and binary formats are unsupported. RCC needs write access to content/RCCPlaces. The renderer strips scripts, sounds, HopperBins and external content URLs. Use trusted assets. Models that rely on hosted textures may look different.

### Place render

Send `POST /OpenJob` with `placeUrl` pointing to an XML place. This example reads `content/Thrillville.rbxl` directly. RCC extracts the Workspace and uses the first direct Camera child when available.

```json
{
  "jobType": "render",
  "renderType": "place",
  "placeUrl": "rbxasset://Thrillville.rbxl",
  "width": 1280,
  "height": 720,
  "hideSky": false,
  "delayMs": 0
}
```

For backwards compatibility, `"place": "Thrillville.rbxl"` still loads an existing prepared Model at `content/RCCPlaces/Thrillville.rbxm`. Send exactly one of `placeUrl` and `place`.

| Field | Default | Accepted values |
| --- | --- | --- |
| `placeUrl` | Required unless using `place` | Local `rbxasset://Name.rbxl` or a direct XML place URL at the configured origin |
| `width`, `height` | 1280 × 720 | Integers from 1 to 2048 pixels each |
| `hideSky` | `false` | Set to `true` to key out the pink sky using the included content files. |
| `delayMs` | 0 | Integer from 0 to 5000. Increase this if assets need time to load. |

**Save the PNG with PowerShell.** Set `RCC_TOKEN` in the shell to the same value the host uses. A successful request returns HTTP 200 with the PNG encoded as plain base64 text.

```powershell
$headers = @{ Authorization = "Bearer $env:RCC_TOKEN" }
$body = @{
    jobType = 'render'
    renderType = 'place'
    placeUrl = 'rbxasset://Thrillville.rbxl'
} | ConvertTo-Json -Compress

$png = Invoke-RestMethod -Method Post -Uri 'http://127.0.0.1:64989/OpenJob' `
    -Headers $headers -ContentType 'application/json' -Body $body -TimeoutSec 30
$path = Join-Path $PWD 'Thrillville.png'
[IO.File]::WriteAllBytes($path, [Convert]::FromBase64String($png))
```

If a render fails, verify the origin, the XML file and write access to `content/RCCPlaces`.

### Game server

Starting with v1.1.4, RCC launches game-server workers with the client's built-in `-No3D` option. Each worker uses a hidden Studio document for simulation and networking. It skips the graphics device and frame capture setup. Check `/GetJob` for `3D rendering disabled, UDP port verified` when startup succeeds.

The parent still needs a working Direct3D 9 viewport for render jobs. Leave `-No3D` off the parent command line. No request fields or saved graphics settings need to change.

A game job returns HTTP 202. Poll /GetJob with the jobId to check startup. Replace the example place with an existing local file.

```json
{"jobType":"gameserver","jobId":"example","port":53640,"placeUrl":"rbxasset://Example.rbxl","expirationInSeconds":300}
```

Use a JSON object with jobId for status and close. Include expirationInSeconds for renewal. The control API listens on loopback. Game servers can bind UDP ports on other interfaces, and the legacy client may make external network requests.

### Extra

Shadows and bevels affect the appearance of rendered images. Configure them in the parent Studio client.

## Third-party notices

Microsoft Detours is distributed under the [MIT license](DETOURS-LICENSE.txt). The notice is also embedded in the DLL as resource 103.
