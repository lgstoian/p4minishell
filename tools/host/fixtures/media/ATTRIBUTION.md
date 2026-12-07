# Media dogfood fixtures — provenance and licences

These files are the fixtures for `tools/dogfood_media.py`, which pushes them to
`sd:/MEDIA/` and exercises reading, rendering, playback and mic capture on real
hardware. They are third-party or project content, never invented placeholders.

| File | Source | Licence | Attribution |
|---|---|---|---|
| `pride.epub` | Project Gutenberg eBook #1342, *Pride and Prejudice* (Jane Austen) | Public domain (US) | Project Gutenberg, https://www.gutenberg.org/ebooks/1342 |
| `pride.html` | Project Gutenberg #1342 HTML edition (images variant) | Public domain (US) | Project Gutenberg, https://www.gutenberg.org/ebooks/1342 |
| `large.md` | The P4MiniShell documentation set (`command.md`, `batch.md`, `web.md`, `API.md`, `documentation.md`, `SDK.md`, `file_support.md`) concatenated | MIT (this project) | P4MiniShell contributors |
| `fixture_44k_mono.wav` | "Dagoz Artist Bar, Karandini Road", Sound of Nairobi Project, Internet Archive item `son-zoom0030-dagoz_artist_bar-2019` | CC BY 4.0 | Sound of Nairobi Project — http://creativecommons.org/licenses/by/4.0/ |
| `logo.bmp`, `pix.png`, `bgimg.html` | P4MiniShell `apps/website/` payloads | MIT (this project) | P4MiniShell contributors |

`fixture_44k_mono.wav` is derived from the archive's 24-bit/48 kHz stereo
original, down-converted to 16-bit/44.1 kHz mono because that is what the
firmware `wavplay` accepts (`components/audio`). The conversion is lossless in
structure (no re-encoding) and keeps the full 28 seconds.
