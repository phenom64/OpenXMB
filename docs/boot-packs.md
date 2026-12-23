# Swappable Coldboot & Gameboot Packs

OpenXMB supports modular, drop-in **Coldboot** and **Gameboot** packs without recompiling. Built-in styles (`Standard` and `Prototype 0.90`) are always available, and any folder placed in the user boot-pack directories automatically appears in **Settings → System Settings → Coldboot Style / Gameboot Style**.

## Your Own Text or Logo

You don't need a pack to change the words or the logo. In **Settings → System Settings**:

- **Coldboot Text** and **Coldboot Logo** replace the line written over the startup wave.
- **Gameboot Text** and **Gameboot Logo** replace the logo shown when a game starts, PlayStation 3 games included. PS1, PS2 and PSP games keep their own.

Logos can be SVG, PNG or JPEG, plus WebP. Use a transparent background; SVGs stay sharp at any resolution. A logo wins over text, and clearing a field brings the original back.

Themes can carry the same things. **Create Custom Theme** saves whatever is set above, or add this to a theme's `theme.json`:

```json
"intro": {
  "coldboot-text": "Kitchen Arcade",
  "gameboot-logo": "intro/logo.svg"
}
```

The keys are `coldboot-text`, `coldboot-logo`, `gameboot-text` and `gameboot-logo`. A theme can also replace the intro sounds with `sounds/coldboot.ogg` and `sounds/gameboot.ogg`. What you choose in Settings beats the theme, and the theme beats the pack.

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
- **Logo:** `logo.svg`, `logo.png`, `logo.webp`, `logo.jpg` or `logo.jpeg`; gameboot packs can also use a PS3 `custom_render_plugin.rco`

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
| `logo` | Both | Relative path inside the pack folder to an `.svg`, `.png`, `.webp` or `.jpg` logo, or a PS3 `.rco` for gameboots. |

> Note: PlayStation 1 (DuckStation) and PlayStation 2 (PCSX2) launches use the fast logo-less emulator-native handoff so the emulator's own BIOS animation plays uninterrupted.
