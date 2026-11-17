CyberTasks: process-local general task and periodic UI scheduling

Each Qt application owns one Runtime and one ApplicationTasks lifetime guard.
CPU, local I/O and network have separate QThreadPools, default 2 workers each.
Workers start on demand and expire after 5 idle seconds. This is a maximum of
6 general workers per process, not a claim about total OS or driver threads.

Each domain admits at most 64 outstanding tasks, including running work.
Interactive, Normal and Maintenance priorities share a bounded queue. Eight
priority selections are followed by an oldest-runnable selection. Eight admission
slots are reserved for interactive work at the default capacity. Local I/O also
reserves one execution slot against background work when its worker limit > 1.
A running task cannot be preempted. Running interactive native I/O can still use
all slots; capacity is not a hard response-time guarantee.

Serial keys preserve FIFO and non-overlap within one domain, across priorities.
They are not cross-process locks, nor cross-domain transactions. Replacement keys
cancel superseded queued jobs. Both keys must identify a bounded resource/owner,
not be generated for every retry. TaskScope invalidates old results when a page
closes or changes; running tasks must check their own cancellation for early exit.
No task may synchronously wait for a child task in the same runtime.

submit returns optional<QFuture<T>>. Rejection is explicit. Never caller-run heavy
work on rejection. Coalesce retries and retain only current requests. Submit.h
adapts result/error APIs using a cheap explicit failure value. It does not invent
successful business results. Work captures immutable values or owned state;
QFutureWatchers deliver to context-bound UI receivers with generation checks.

ApplicationTasks delays normal Qt Quit with an active UI loop until admitted work
releases its captures. Qt close handlers retain their right to veto exit; admission
stops on confirmed aboutToQuit, so a canceled exit does not disable future work.
Taskbar's persistence gate can stop admissions earlier after approving pin saves,
discard optional queued jobs, then drain asynchronously. Required writes remain
admitted. Direct exit and verification paths drain before Qt teardown. Native calls
are never forcibly terminated. Network/location/provider and cancellable scan
jobs register nonblocking requestStop hooks. Approved shutdown signals their
existing native cancellation flags outside queue locks, preserving typed future
completion; required writes remain unhooked and finish normally. Hook failures
are contained and counted. Image windows and backup dialogs do not join shared
general pools. Protected media/COM, process-owned database, physics and helper
executors retain their own lifecycles.

PeriodicScheduler is a deadline queue using one single-shot QTimer per cadence
group. The plugin group remains separate from general UI cadence so plugin
throttling does not alter UI clocks. No active registrations means no wakes.
Missed periods are skipped; callbacks yield after about 2ms or 256 deliveries.
Callbacks cannot be preempted. PeriodicTask provides RAII subscriptions and
PeriodicTimer adapts signal-based consumers without a QTimer per owner. These
objects are UI-thread only. Names, intervals, pause states and bounded per-owner
callback totals/maxima can be inspected without allocating per-frame samples.
Temporary retry, debounce, finite-animation and operation deadlines remain local.
Audio/COM/media/GPU/helper-process clocks retain their original requirements.

Counters have bounded storage, no statistics thread or default periodic logging.
They expose admission, overload, concurrency, replacements, queue/execution wall
time, wakes, callback duration and failures. Task snapshots are bounded by queue
capacity. CYBER_TASK_REPORT_DIR optionally writes one snapshot per application,
overwriting its fixed JSON file. CYBER_TASK_REPORT_DELAY_MS is clamped to 1-300s,
default 60s. Reports contain task labels and counters, not media paths or secrets.
An optional CYBER_TASK_REPORT_WARMUP_MS (0-300s, default 0) adds one baseline
snapshot before the delayed final snapshot. The two fixed files allow settled
callback count/wall-time deltas without a persistent sampling timer.
All timing is CPU-side wall time; it must never be labeled GPU utilization.

Integrations include catalog/index/preview work, search, background/image layers,
network/location/weather/air/AI requests, backup/theme/pack operations, Image
path and directory requests, Player imports and Monitor exports. Persistent UI
refresh, Island animation/clock, statusbar clock, taskbar music/weather/visibility,
service deadlines, retention, Files UI motion and file-time boundaries share the
scheduler. See the core repository's task-runtime inventory for retained native,
media, database, physics, input, helper and opt-in diagnostic mechanisms.

Build targets: cybertasks_tests, cybertasks_policy_tests, cybertasks_periodic_tests,
cybertasks_shutdown_tests. Include using libraries/task-runtime/<header>.h from
the public repository root. Ordinary implementations and ownership are in .cpp;
only typed QFuture submission/adaptation templates are defined in headers.
