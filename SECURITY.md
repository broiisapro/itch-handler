# Security

This program reads files that come from somewhere else, so a crash or a read outside the buffer on a broken file counts as a security problem. So does anything that lets a file write outside the output folder.

## Reporting a problem

Open an issue that says you found a security problem, without the details and without the file that causes it. You will get an answer there with a private way to send the rest.

Only the newest release and the `main` branch are fixed.

## What is checked already

- Every pull request runs all tests with AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer, and fuzzes the reader and the decoder for a minute each. Every night they are fuzzed for ten minutes each.
- The packages the build needs have fixed versions, and the steps in CI are pinned to a commit.

A release holds the source and a `SHA256SUMS` file. To check a download:

```bash
shasum -a 256 -c SHA256SUMS
```
