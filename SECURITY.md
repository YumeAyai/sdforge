# Security and hardware safety

## Scope

SDForge is a local diagnostic tool that talks directly to SD/MMC cards and,
in rescue mode, to GPIO pins. The relevant risks are:

- disturbing a mounted filesystem or the root device;
- leaving GPIOs or pinmux in an unexpected state;
- hanging a card or bus with an unsupported/vendor command;
- exposing card serials or data in traces;
- the usual local privilege issues of a tool that may run as root.

## Design mitigations

- No write, erase, lock or vendor-write path exists.
- Native command policy and the transport layer refuse data writes.
- GPIO rescue is explicit (`--spi`), checks for mounted `/dev/mmcblk*`
  devices, and does not unbind drivers.
- Pinmux changes are dry-run by default, require `--apply --yes`, read back
  the value and register an `atexit` restore.
- Traces are local files chosen by the user and are not uploaded.
- The tool does not shell out, does not use the network, and does not
  evaluate environment data as code.

## Residual risks

- A card or bus can hang; timeouts bound the host, not the hardware.
- A crash or power loss can leave pinmux/GPIO state changed.
- An unknown command sent with `--unsafe` can change card state.
- A trace can contain sensitive data.
- Running SDForge as root on a production system is inherently risky.

If you are not prepared to recover the board manually, do not use rescue
mode on it.

## Reporting

For a vulnerability that could damage hardware, corrupt data, or expose
information, do not open a public issue. Contact the maintainer privately
(the repository owner’s security contact) with:

- affected version/commit;
- command line and trace;
- impact and reproduction;
- whether hardware was damaged.

Ordinary bugs and documentation issues belong in the public tracker.

## Supported versions

Security fixes are applied to the current development branch. v0.4 is a
historical single-file prototype and is not supported.
