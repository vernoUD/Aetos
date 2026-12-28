# Changelog

## 0.2.0

- The Win32 runner waits when idle, wakes on input or a thread-safe `RedrawRequest`, and continues drawing while controls animate or the UI needs another frame to settle.
- The runner rebuilds its D3D11 and Direct2D resources after device removal or reset while retaining the `Ui` instance. Embedded hosts can follow the device recovery procedure in the README.
- The default centered card now has an opt-in full-window layout. Split panes support pointer and keyboard resizing, per-pane minimum widths, and clipped content.
- Portability tests cover animation scheduling, split panes, and narrow and wide layouts. CI runs the tests with AddressSanitizer and UndefinedBehaviorSanitizer.
