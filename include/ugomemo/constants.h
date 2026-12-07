#ifndef UGOMEMO_CONSTANTS_H_
#define UGOMEMO_CONSTANTS_H_

// Constants not unique to any particular format

#define SHA256_SIZE 32
#define SHA1_SIZE 20
#define MD5_SIZE 16
#define CRC32_SIZE 4

// Seconds from the Unix epoch to January 1, 2000 00:00:00. File timestamps
// count seconds from there in the console's local time (no time zone is stored).
// Was 946706400 up to 0.0.2, which is 06:00 and put every timestamp 6 hours late.
#define DSI_EPOCH 946684800

#define FLIPNOTE_USERNAME_LENGTH (11 * 2)  // 10 characters + null terminator in UTF16-LE

#endif
