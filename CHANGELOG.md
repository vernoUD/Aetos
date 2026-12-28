# Changelog

## 0.2.0

- The Win32 runner waits when idle, wakes on input or a thread-safe `RedrawRequest`, and continues drawing while controls animate or the UI needs another frame to settle.
- The runner rebuilds its D3D11 and Direct2D resources after device removal or reset while retaining the `Ui` instance. Embedded hosts can follow the device recovery procedure in the README.
- The default centered card now has an opt-in full-window layout. Split panes support pointer and keyboard resizing, per-pane minimum widths, and clipped content.
- Portability tests cover animation scheduling, split panes, and narrow and wide layouts. CI runs the tests with AddressSanitizer and UndefinedBehaviorSanitizer.
- Device recovery retries hardware creation after 100, 250, and 500 ms while the window continues to handle messages. WARP is attempted after those retries. Startup can still fall back immediately.
- The read-only Process Monitor demo uses background snapshots, a searchable and sortable process table, a resizable inspector, and 60-second CPU and memory histories. Its fixed `--demo-data` mode is used for the README screenshots and recording.
- Tables accept an optional custom header callback for interactive controls such as sortable column headings. Tests cover header activation, process filtering and sorting, CPU calculations, and PID reuse.
