# Instructions for AI assistants (Codex, Claude)

## Repository layout
- `renderer/`: C display/OpenGL renderer (`renderer/geodata/` holds geographic/zone `.dat` tables)
- `dashboard/`: Go web dashboard
- `helper/`: Python helper services & Windows installer tests
- `os/`: OS image, boot & slot health scripts/tests

## Token & search hygiene
- `.ignore` excludes `renderer/geodata/*.dat` (~9+ MB) and `maps/output/` from default agent searches. Open specific `.dat` files directly by exact path when needed.
