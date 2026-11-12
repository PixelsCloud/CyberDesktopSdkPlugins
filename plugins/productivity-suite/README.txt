CyberDesktop Productivity 1.0 — Windows x64 /MT, C ABI 1

12 fixed rectangular layouts: timer, tasks, countdown, network, disk, notes, RSS.
Each instance has independent bilingual settings and external selectable fonts.
Install the self-contained .cdpkg through CyberDesktop's plugin settings.

Mechanical network, storage and focus timers are separate plugins supplied by
plugins/mechanical-instruments, with their own IDs, modules, previews and packages.
Search for the Mechanical tag in the catalog to add them. These original plugins
retain their original style and do not offer a runtime skin selector.

Timer: click Start/Pause or Reset. Focus completion stays visible; automatic
break is optional. Running timers use a persisted wall-clock deadline, so they
continue while the desktop is hidden or restarted. No full-screen redraw.
The default 2×2 focus timer uses a thin marked dial, centered tabular readout,
Start/Pause pill and separate Reset button. Light, dark and warm apricot color
presets share one layout; its panel is inset exactly 6 logical pixels per side.
Tasks: add through the header input dialog or edit one task per line (max 20).
Each row has a confirmed Delete action; completed rows are muted with a strike.
The title and Add button stay fixed while the list scrolls by wheel or dragging
the scrollbar. New tasks append unchecked; duplicate text remains independent.
Task edits, completion and scroll offset persist across restarts. Native dialogs
are asynchronous, use the shared CyberGlass controls and are canceled on hide
or destruction. The default todo view has no idle polling or animation timer.
Tasks retain the 4×2 layout; the 4×1 layout is retired across all default themes.
Matching task text retains completion, including duplicates in original order.
Countdown: strict YYYY-MM-DD. Annual Feb 29 events use the next leap-year date.
The default 2×1 and 4×1 countdowns use separate layouts with a calendar icon,
an ink-centered day/unit group and theme-colored roles. The 4×1 layout also
shows the target date. Both panels have a six-pixel inset on every outer side;
light, dark and jade color presets retain the existing date/annual calculation.
Network: existing host system sampler, bytes/second, 60 samples of history.
The default 4×1 layout places download/upload side by side with large values;
2×1 stacks two compact rows. Both have independent per-direction mini histories,
separate fitted number/unit typography, fixed direction colors and six-pixel
outer insets. Light, dark and pale-blue presets share the same layout strategy.
History remains optional; hidden instances suspend their existing subscription.
Disk: local drive root only (C:\). Background reads every 30s by default;
shows quota-available free space and total drive usage separately.
Notes: multiline text, click to copy all or individual lines. No clipboard spying.
RSS retains only the 4×2 layout; 4×1 is retired across light, dark and color themes.
The default view uses a multi-line headline, source icon, local publication time,
original-article link and page count. Loading/empty/offline states share the same
layout; the host supplies the six-pixel outer inset. No new polling is introduced.
RSS: RSS 2.0, RSS 1.0/RDF and Atom; default Qt Blog; custom HTTP(S) feed URL.
Click headline opens the original article. Arrows/wheel browse. Background
host content.feeds service; up to 4 MiB per decoded response, bounded redirects/timeouts.
The host parses RSS/Atom without DTDs or external entities. Failed refresh retains headlines
in memory and marks them stale. Feed content is not bundled or redistributed.

Icons: Lucide, ISC/MIT. URL validation: libcurl. JSON: nlohmann/json.
HTTP and XML/HTML parsing run in the host, not in the plugin DLL.
Dependency notices and original SVG icons are included in each package.

主画布、实际 DPI、透明抗锯齿、预乘读回和 PNG 导出统一使用 CyberCanvas；计时器由 SDK Timer 事务性管理，专用排版、视图、后台数据/图片与实例状态保持原有行为。

默认磁盘空间采用独立的 2×1 和 2×2 布局：百分比为已使用率，容量明确标注可用及总计。
90% 及以上使用可编辑警示色；普通占用条、字体、盘符、采样间隔及原外观设置保留。
容量单位与旧格式共用转换器；无效/未就绪数据不显示为 0%，绘制不新增采样或重绘定时器。
完整占格四边各留 6px，由宿主安全区域提供；程序按实际 DPI 绘制。
