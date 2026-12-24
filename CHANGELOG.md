# Changelog

What changed in each release. New notes go under **Unreleased** while the work is done; a release moves them under its version, and the release workflow publishes that section as the GitHub release notes (it refuses to release a version without them).

## Unreleased

Flash the new firmware to get these. Your settings and the visits on the card stay.

- **The visits on the card are safer.** A card that couldn't tell its free space for a moment, or that was full of other files, could lose all its visits to make room for one photo. The visits now stay unless deleting some of the oldest really makes room.
- A big bird close to the camera, filling half of the picture, is a visit now. It used to read as a change of light.
- The Visits page says when the card couldn't save the last photo. It used to look like no bird came by.
- The birdhouse starts and opens photos much faster with hundreds of visits, and the page no longer misses small pictures when it loads many at once.
- A live snapshot waits for the detection to finish its frame instead of answering that the camera is busy, and a camera that stops answering no longer restarts the board.
- **Delete all visits** no longer pauses the detection for minutes, and no longer gets stuck when the folder of the visits holds something else.
- The Visits page reads the visits again when you come back to it, and **Show older visits** no longer skips some after you delete others.
- The Camera page looks for a camera that wasn't found each time it opens, and has a **Try again** button.
- With another card in the birdhouse, the browser no longer shows the photos of the old one.
- For scripts: `/api/visits` takes `before=<visit number>` for the next page, and `/api/status` has `storage.saveFailed`.

## v1.0.1 - 2026-11-25

- gizmo-common v2.7.1: the web app writes "Wi-Fi" instead of "WiFi", on the tab and on the Wi-Fi setup page. Flash the new firmware to get it.

## v1.0.0 - 2026-11-24

The first version of Gizmo Birdhouse: an AI Thinker ESP32-CAM in a birdhouse that photographs the birds that come to visit.

- Visit detection with no extra wiring: the camera watches the birdhouse and takes a photo when the picture changes, with a low, medium or high sensitivity and a wait between photos (5 s to 1 h, 30 s by default) so a bird that stays, like one sitting on its nest, isn't photographed every second. Changes of light across the whole picture are left out.
- The photo of each visit, and a small picture of the moment the bird was seen, saved on the microSD card of the ESP32-CAM with the date and time (from the internet). When the card fills up, or after 1000 visits, the oldest visits make room for the new ones.
- A web app built into the firmware, in English and Italian: the **Visits** tab shows the visits newest first, with their photos to save or delete, the **Camera** tab takes a snapshot right now and sets how visits are photographed (sensitivity, wait, resolution, flash), the **Device** tab shows the device and resets its settings, and the **Wi-Fi** tab changes the network.
- A small HTTP API for scripts and home automation: `/api/status`, `/api/visits`, `/api/visits/photo`, `/api/capture` and `/api/settings`.
- A Markdown guide for AI agents at `/llms.txt` (and at `/` for agents that ask for Markdown), with the birdhouse's API and its address filled in, so an agent can look through the visits on its own.
- Wi-Fi setup from the phone, through the `Gizmo-Birdhouse` hotspot and its captive portal, then `gizmo-birdhouse.local` on your network.
