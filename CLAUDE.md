# Working alongside other agents

Several agents often work on this repo at the same time. These rules keep them out of each other's way.

## One worktree per task

- Start every task in a **fresh git worktree** on its own branch, made from the current `main`. Use the EnterWorktree tool, or run:
  `git worktree add .claude/worktrees/<task> -b <task> main`
- **Never edit files in the main checkout** (`/home/pango/repo/crime-sim`). It is only for integrating into `main`.
- **Never share a worktree.** If you find uncommitted changes you didn't make, stop. Check `ListAgents`, tell that session, and move to your own worktree.
- Build inside your own worktree with `-j8` at most. The presets put the build in `<worktree>/build/<preset>`. To reuse the main checkout's downloaded dependencies without refetching:
  ```
  D=/home/pango/repo/crime-sim/build/deps
  cmake --preset debug -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
    -DFETCHCONTENT_SOURCE_DIR_ENTT=$D/entt-src -DFETCHCONTENT_SOURCE_DIR_TASKFLOW=$D/taskflow-src \
    -DFETCHCONTENT_SOURCE_DIR_DOCTEST=$D/doctest-src -DFETCHCONTENT_SOURCE_DIR_GLAD=$D/glad-src \
    -DFETCHCONTENT_SOURCE_DIR_GLFW=$D/glfw-src -DFETCHCONTENT_SOURCE_DIR_IMGUI=$D/imgui-src
  cmake --build --preset debug -j8
  ```

## Tests and simulations: one at a time, kept small

- **Only one agent runs tests or a simulation at a time, and only one set of them.** Run every test binary, headless sim or diagnostic through the lock, which waits for whoever holds it:
  `tools/exclusive-run.sh build/debug/crime-sim-tests -tc="police*"`
- Never start several test runs or simulations at once, whether in parallel, in the background or one per seed. Run them one after another.
- Keep each one small. Run only the test cases the change touches (`-tc=`/`-ts=`), and the full suite only before integrating. Give sim executors at most 2 workers, and use the smallest town and shortest run that answers the question.

## Commit often

- Commit at every working step: small, coherent commits that build and pass the tests. Don't sit on large uncommitted changes. Other agents can only build on what has been committed.
- Stage explicit paths (`git add <file>…`), never `git add -A` or `git add .`.

## Rebase from main, fast-forward into main

- **Rebase onto `main` regularly**: before starting each step, and always before integrating (`git rebase main`). Resolve conflicts in your own branch, then rebuild and rerun the tests.
- **Integrate as soon as a step is finished and its tests pass**, rather than letting a branch drift for days:
  1. `git rebase main` in your worktree, then rebuild and test.
  2. Fast-forward main from the main checkout:
     `git -C /home/pango/repo/crime-sim merge --ff-only <task>`
  3. If that refuses because `main` moved, go back to step 1. Never make merge commits on `main`; keep history linear.
- Only rebase your own branch. Never rebase or rewrite `main`, or any branch another agent is using.
- Never push to `origin` unless the user asks.

## Stats panel

- When a feature is done, add its numbers to the stats panel (`src/app/stats.cpp`) in the same branch: counts of people in each new state, running totals of new events, and anything else that shows at a glance whether the feature is working.
- Record them in the single sampling pass `stats_sample()`, as a gauge (a value now), a counter (a running total, shown per hour) or a spread (one value each for many). Attach `members` so the panel can list who counts, and give an `expected` range wherever a value should never leave one.

## Core logic boundary

- Decision code (what a character or an organization chooses to do) lives in `logic/` and may only use the interface in `logic/api/`. It must never reach the simulation, entt or true state; the build enforces this. See `docs/core-logic.md`.
- **Never change `logic/api/`, or the include paths and links of the `crime-sim-logic` target, without the user's approval.** If logic needs something the interface doesn't offer, stop and propose the change: what to add and why.
- Debug-only truth (who really did it, true identities) never goes into anything logic can see. Keep it in sim-side tables for panels, stats and tests.

## Finishing

- Once the branch is fully in `main` and nothing is left uncommitted, remove the worktree and delete the branch: `git worktree remove .claude/worktrees/<task>` and `git branch -d <task>`.
- Before ending a session, either integrate your work, or commit it on your branch and tell the user it isn't in `main` yet.
