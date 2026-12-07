# Changelog

## 0.0.3: Memory-safety fixes, KWZ audio offset
- KWZ video: line indices above 6560 no longer read past the line tables
- KWZ audio: `kwz_decode_track_alloc` sizes its buffer from the track (tracks
  over 512KiB overflowed the fixed 4MiB buffer) and clamps the initial step index
- KWZ audio: `kwz_decode_track_alloc` decodes from the start of the track data
  instead of 8 bytes into it
- KWZ audio: `kwz_compute_track_digest` had the same 8-byte offset (digest and best step index
  were computed over shifted data, 8 bytes past the end of the track). Digests from earlier
  versions do not match
- KWZ: reject KSN sections too small for their header (CRC length underflow)
- KWZ: usernames were cut off after 6 characters
- KWZ: free the previous table when a file has more than one KMI section
- PPM video: bounds-check the frame offset table and the frame header
- gzip input is capped at 256MiB decompressed; library code no longer calls `exit()`
- `strdup` replaced (undeclared under `-std=c99`, truncated the pointer on 64-bit)
- Add `kwz_close()` and `ugomemo_free()` for FFI callers
- Shared library is no longer built with `-march=native`
- OpenSSL and GMP are no longer needed: SHA-1, SHA-256, CRC32 and RSA are built in. zlib is the
  only dependency left and is optional (`make NO_ZLIB=1`)
- Add `kwz_open_mem()` / `ppm_open_mem()` to parse from memory, and `ugomemo_version()`
- Fix a double free when a file read comes up short (I/O error, file truncated while reading)
- Timestamps were 6 hours late: `DSI_EPOCH` is now 946684800 (2000-01-01 00:00:00), not 946706400
- RSA: a signature value that is not below the modulus is rejected instead of being reduced
- Bounds checks no longer rely on `offset + size` not wrapping (32-bit targets); NBF/NPF length
  checks no longer wrap, and `nbf_decode` checks the image size
- PPM: the "lock flag is not 0 or 1" warning tested the wrong variable and never fired; it is a
  warning only now
- Input files over 256MiB are refused; gzip detection requires the full `1F 8B` magic
- `UGOMEMO_QUIET` build option silences stderr diagnostics; `UGOMEMO_VERSION` now tracks the release
- Add unit tests (`make test`, ASan + UBSan) and CI

## 0.0.2: Bug fix for KWZ video
- Small KWZ video decoding error fixed

## 0.0.1: Initial commit
- Core functionality for the library
