# uhci

UHCI controller core.

Its interrupt QHs hang under a static tree of 63 QHs with 32 leaves, each under the node of its polling period (`src/common/usbsched.c`; design record 0021).
