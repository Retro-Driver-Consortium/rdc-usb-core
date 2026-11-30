# ohci

OHCI controller core.

Its interrupt EDs hang under a static tree of 63 skipped EDs with 32 leaves, the structure of OHCI 1.0a, section 5.2.7.2, each under the node of its polling period (`src/common/usbsched.c`; design record 0021).
