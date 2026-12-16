# Instructions for Claude

The project conventions are in AGENTS.md, shared with the other agents:

@AGENTS.md

## Project identity

The project's name is **Wu Shi Recomp** (repository and short name `wushi-recomp`; the launcher `WuShiLauncher.exe`).
Public-facing text (`README.md`, `CREDITS.md`, release notes, `.recomp.json`, the launcher's texts) uses that name and
describes the project by its own stack: the PlayStation 2 PAL release `SLES-53524`, static recompilation of the R5900
code with ps2x-toolkit, the VU0 and VU1 microcode translated ahead of time, the GS drawn on Vulkan by paraLLEl-GS, the
SPU2 sound in the IOP, C++20, the native Windows launcher. Do not name ports of the game for other platforms or their
repositories there; credits thank people in `CREDITS.md`, with neutral wording. Research notes (`docs/MKSM.md`,
`docs/research/`) keep naming their sources as they are, so that every finding can be traced.

## Agents

Whenever the work needs it, set up agents (subagents, workflows) to help with the project. Each one is set up for the
need at the time: its model, its reasoning effort, its tools, and whether it works in a worktree of its own. Give each
a narrow job, tell it what is already known, and have it write its results to a file as it goes.

The rules of AGENTS.md hold for agents too. Only one instance of the game runs at a time and nothing is built while
it runs: agents that only read (reverse engineering, review) can work in parallel, while builds and game runs stay
with one agent or with the main session.
