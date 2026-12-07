# Swappable Coldboot & Gameboot Packs

OpenXMB supports modular, drop-in **Coldboot** and **Gameboot** packs without recompiling. Built-in styles (`Standard` and `Prototype 0.90`) are always available, and any folder placed in the user boot-pack directories automatically appears in **Settings → System Settings → Coldboot Style / Gameboot Style**.

## Pack Locations

OpenXMB scans both its install asset directory and your user data directory (user packs override built-in or system packs of the same folder ID):

- **Coldboot packs:** `<user_data>/boot/coldboot/<pack-id>/`
- **Gameboot packs:** `<user_data>/boot/gameboot/<pack-id>/`

Default `<user_data>` paths:
- **Windows:** `%LOCALAPPDATA%\OpenXMB`
- **Linux:** `~/.local/share/OpenXMB` (or `$XDG_DATA_HOME/OpenXMB`)
- **macOS:** `~/Library/Application Support/OpenXMB`

## Drop-In Files (No JSON Required)

Drop any of the following files inside `<pack-id>/` and OpenXMB will discover the pack automatically:

- **Coldboot audio:** `coldboot.ogg`, `coldboot.wav`, `sound.ogg`, `sound.wav`, `startup.ogg`, `startup.wav`
- **Gameboot audio:** `gameboot.ogg`, `gameboot.wav`, `sound.ogg`, `sound.wav`, `cue.ogg`, `cue.wav`
- **Gameboot logo:** `logo.png`, `logo.webp`, `logo.jpg`, or a PS3 `custom_render_plugin.rco`

## Optional `manifest.json`

Add a `manifest.json` inside `<pack-id>/` to customize the display label, wave animation style, text, or asset paths:

```json
{
  "name": "My Custom Boot",
  "style": "prototype_090",
  "identity_text": "Custom Coldboot Title",
  "wordmark": "Custom Gameboot Wordmark",
  "audio": "my_sound.ogg",
  "logo": "my_logo.png"
}
```

| Field | Applies To | Description |
| --- | --- | --- |
| `name` | Both | Display label shown in System Settings (defaults to folder name). |
| `style` | Both | Wave animation preset: `"standard"` or `"prototype_090"`. |
| `identity_text` | Coldboot | Text swept in during the coldboot intro. |
| `wordmark` | Gameboot | Text wordmark when no custom logo image is supplied. |
| `audio` | Both | Relative path inside the pack folder to an `.ogg` or `.wav` sound cue. |
| `logo` | Gameboot | Relative path inside the pack folder to a `.png`, `.webp`, `.jpg`, or PS3 `.rco` logo. |

> Note: PlayStation 1 (DuckStation) and PlayStation 2 (PCSX2) launches use the fast logo-less emulator-native handoff so the emulator's own BIOS animation plays uninterrupted.
