# ehci

EHCI controller core.

Its interrupt queue heads hang under a static tree of 63 halted queue heads with S-mask 01h and 32 leaves, each under the node of its polling period, with its S-mask from its period and phase and a high-speed endpoint's multiplier from wMaxPacketSize (`src/common/usbsched.c`; design record 0021).
