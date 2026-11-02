# Icon sharpness implementation plan

Approved in chat: rasterize theme icons at the final physical size rather than fixed decode buckets. Preserve thumbnail policy, bounded caches and resize stability. Work inline on main; no agents.

1. Add runtime regression for exact final size after debounce and stable requests during continuous resize; add SVG coverage at DPR 1, 1.25, 1.5, 1.75 and 2. Observe RED.
2. Replace grid decode buckets with a 120 ms trailing update of the final logical extent. Initial layout and zoom should populate without waiting for resize debounce. Existing mipmap policy remains useful during interactive resize.
3. Round the SDK file-icon physical extent upward; render selected SVG/raster into that physical request without converting the target back through rounded logical pixels. Preserve no-upscale behavior for small raster assets, candidate selection and cache keys.
4. Run focused and existing icon/preview suites on Aether, including fractional-scale runtime runs; update source-level test to defer native behavior checks to runtime tests.
5. Commit the changes, then refresh local Release-for-use binaries so launcher uses the improvement. Keep the user's existing .gitignore and app_id edits outside commits.

## Verification and decisions

- RED: runtime requested 48 pixels for a 46-pixel icon; the 1.75× service fixture returned 159 instead of 160 pixels.
- GREEN: exact final raster after resize; requests stayed unchanged during a continuous 180 ms resize; SVG filled the full canvas at DPR 1, 1.25, 1.5, 1.75 and 2.
- Runtime test also passed in independent Qt processes using QT_SCALE_FACTOR=1.25/1.5/1.75/2; the test records the actual window DPR.
- All icon service/provider/preview runtime suites passed. Python QML suite: 56 passed. Removed source-text bucket assertions, replaced by the behavior test above.
- SDK install/relocation test and all 18 graphical tests passed under XCB/OpenGL.
- Existing 512-logical-pixel request bound and cache budget remain. No theme lookup policy or thumbnail-generation changes.
- User edits in .gitignore and explorer_application.cpp are preserved outside the commits.
