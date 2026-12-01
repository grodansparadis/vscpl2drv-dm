# Changes in vscpl2drv-dm

Every change that goes into a release is listed here, newest release first.
Add each change under **Unreleased** when it is made. When a release is
tagged, rename **Unreleased** to the version and date, and start a new
**Unreleased** section above it.

## Unreleased

- The vscp sources are fetched with CMake FetchContent (cmake/vscp-sources.cmake,
  pinned to vscp d75d4f5c6 with a SHA256 check) instead of the vscp git submodule.
  Use -DFETCHCONTENT_SOURCE_DIR_VSCP_SOURCES=/path/to/vscp to build against a local
  vscp checkout.
- Replaced the external README logo with a locally included, attributed VSCP logo.
- The vscp submodule (vscp) points to the latest vscp master (d75d4f5c6)
- Fixed README (37d84d7)
- Added some initial info  to the README (900fbd6)
- Added submodule (9d67dc4)
- Initial commit (70265e0)

No release has been tagged yet.
