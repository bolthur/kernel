
SUBDIRS = ${subarch_subdir}

DIST_SUBDIRS = v6 v7 v8

noinst_LTLIBRARIES = libarm.la
libarm_la_SOURCES = \
  debug/cache.c \
  mm/virt.c \
  arch.c \
  delay.c \
  elf.c \
  firmware.c \
  initrd.c \
  interrupt.c \
  io.c \
  stack.c \
  yield.c

if PAGING_HAS_LPAE
  libarm_la_SOURCES += \
    mm/virt/long.c
else
  libarm_la_SOURCES += \7
    mm/virt/short.c
endif
