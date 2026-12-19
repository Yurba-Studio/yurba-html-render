# Testing

The library has no test program of its own: the workspace check in YurbaBrowser draws through it. From Git Bash in the
workspace folder:

```
bash YurbaBrowser/tools/scripts/check.sh --build
```

It checks, through this container:

- the regression pages and reftests;
- browser tests such as `tools/tests/browser/image-pixels.mjs`, which checks that a picture whose pixels were freed is
  decoded again; `YURBA_HTML_TEST_NO_REMAKE=1` turns that decoding off, for the test's own check that it can fail.

Reference-test runs set `yurba::html::render::container::lcd_text` to `false`, so text has no ClearType and matches other engines'
test setups. `YURBA_HTML_LAYER_CACHE=0`, `YURBA_DRAW_SHADOW_CACHE=0` and
`YURBA_HTML_FILTER_CACHE=0` take the caches out of a drawing bug's search (see
[Architecture](04-architecture.md#environment-variables)).
