# 2009M RCCService

An x86 Windows DLL for render and game-server jobs with the 0.16.11.1 client. This project builds **RCC.dll** only. The client, launcher, game files and Microsoft runtime are separate requirements.

This RCCService requires this build: [Download the client from Google Drive](https://drive.google.com/drive/folders/1f3ZRoc7Ieq-kOpK9uKkASMGWOjaM_27N)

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

## Set up RCC_TOKEN

`RCC_TOKEN` is a private password you create for the local RCC API. You don't need a Roblox account token or cookie. RCC reads it once at startup. Your backend sends the same value with each request.

These steps assume your client already loads `RCC.dll` as described under [Compatibility](#compatibility). **Use the same PowerShell window for all three steps.**

### 1. Generate a token

Close any previous RCC instance. In File Explorer, open the folder containing `RobloxApp.exe`, type `powershell` in the address bar and press Enter. Paste this entire block and press Enter.

```powershell
$rng = [System.Security.Cryptography.RandomNumberGenerator]::Create()
try {
    $bytes = New-Object byte[] 32
    $rng.GetBytes($bytes)
    $env:RCC_TOKEN = [Convert]::ToBase64String($bytes)
} finally {
    $rng.Dispose()
}
$env:RCC_TOKEN.Length
```

You should see **44**. That's the length of the generated token. The token itself stays hidden. RCC accepts 32 to 128 ASCII characters. Keep the value out of screenshots, logs and source control.

### 2. Start the client

```powershell
Start-Process -FilePath '.\RobloxApp.exe' -WorkingDirectory $PWD.Path -ArgumentList '-Script "return"'
```

Wait for `Service Started on port 64989` in the RCC console. Starting the client here lets it inherit `RCC_TOKEN`. Double-clicking the executable in File Explorer won't pass along the variable you just set.

### 3. Check authentication

```powershell
$headers = @{ Authorization = "Bearer $env:RCC_TOKEN" }
Invoke-RestMethod -Uri 'http://127.0.0.1:64989/ready' -Headers $headers
```

A response starting with `ready` confirms that the token works and the renderer is ready. Reuse `-Headers $headers` for subsequent requests. If your backend reads `RCC_TOKEN` from its environment, start it from this same window so it inherits the value too.

| What you see | What to do |
| --- | --- |
| Connection refused | Check that the client loaded RCC.dll and the console reported port 64989. If you set the token after launching the client, restart it from this window. |
| HTTP 401 | The token in the request differs from the one RCC read at startup. If you generated a new token, restart RCC and your backend, then repeat step 3. |
| HTTP 503 with `waiting for viewport` | Authentication succeeded. Wait for the Direct3D viewport to open and retry step 3. |

**Next time:** The token is scoped to this PowerShell session. If you close the window and lose the token, stop the running RCC instance and repeat the steps above. Generating a new token in another window won't change a running service's password.

## Runtime

- Without [RCC_TOKEN](#set-up-rcc_token) the main service stays inactive.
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

### Avatar render

An avatar request returns a base64 PNG.

```json
{"jobType":"render","renderType":"avatar","width":400,"height":400,"hideSky":true}
```

### Place render

Send `POST /OpenJob` with `renderType` set to `place`. The request uses a local filename in `place`. The `placeUrl` field belongs to game-server jobs.

```json
{
  "jobType": "render",
  "renderType": "place",
  "place": "Thrillville.rbxl",
  "width": 1280,
  "height": 720,
  "hideSky": false,
  "delayMs": 0
}
```

**Prepare the scene first.** Group the scene objects into a single Model in Studio and export it as `content/RCCPlaces/Thrillville.rbxm` under the client directory. RCC replaces the request's `.rbxl` extension with `.rbxm` when looking up the model. Renaming a place file alone won't convert it. To use a saved viewpoint, include a Camera as a direct child of the Model. RCC uses the first such Camera.

| Field | Default | Accepted values |
| --- | --- | --- |
| `place` | Required | A filename ending in `.rbxl`. Use 1–96 ASCII letters, digits, spaces, underscores or hyphens before the extension. Start with a letter, digit or underscore. |
| `width`, `height` | 1280 × 720 | Integers from 1 to 2048 pixels each |
| `hideSky` | `false` | Set to `true` to key out the pink sky using the included content files. |
| `delayMs` | 0 | Integer from 0 to 5000. Increase this if assets need time to load. |

**Save the PNG with PowerShell.** Set `RCC_TOKEN` in the shell to the same value the host uses. A successful request returns HTTP 200 with the PNG encoded as plain base64 text.

```powershell
$headers = @{ Authorization = "Bearer $env:RCC_TOKEN" }
$body = @{
    jobType = 'render'
    renderType = 'place'
    place = 'Thrillville.rbxl'
} | ConvertTo-Json -Compress

$png = Invoke-RestMethod -Method Post -Uri 'http://127.0.0.1:64989/OpenJob' `
    -Headers $headers -ContentType 'application/json' -Body $body -TimeoutSec 30
$path = Join-Path $PWD 'Thrillville.png'
[IO.File]::WriteAllBytes($path, [Convert]::FromBase64String($png))
```

If RCC reports `GetObjects failed to load prepared place`, check the filename, the `RCCPlaces` directory and the exported model's root class.

### Game server

A game job returns HTTP 202. Poll /GetJob with the jobId to check startup. Replace the example place with an existing local file.

```json
{"jobType":"gameserver","jobId":"example","port":53640,"placeUrl":"rbxasset://Example.rbxl","expirationInSeconds":300}
```

Use a JSON object with jobId for status and close. Include expirationInSeconds for renewal. The control API listens on loopback. Game servers can bind UDP ports on other interfaces, and the legacy client may make external network requests.

## Third-party notices

Microsoft Detours is distributed under the [MIT license](DETOURS-LICENSE.txt). The notice is also embedded in the DLL as resource 103.
