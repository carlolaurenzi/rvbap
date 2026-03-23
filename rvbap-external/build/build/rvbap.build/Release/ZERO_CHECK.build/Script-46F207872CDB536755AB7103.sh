#!/bin/sh
set -e
if test "$CONFIGURATION" = "Debug"; then :
  cd /Users/production/Documents/rvbap-external/build
  make -f /Users/production/Documents/rvbap-external/build/CMakeScripts/ReRunCMake.make
fi
if test "$CONFIGURATION" = "Release"; then :
  cd /Users/production/Documents/rvbap-external/build
  make -f /Users/production/Documents/rvbap-external/build/CMakeScripts/ReRunCMake.make
fi
if test "$CONFIGURATION" = "MinSizeRel"; then :
  cd /Users/production/Documents/rvbap-external/build
  make -f /Users/production/Documents/rvbap-external/build/CMakeScripts/ReRunCMake.make
fi
if test "$CONFIGURATION" = "RelWithDebInfo"; then :
  cd /Users/production/Documents/rvbap-external/build
  make -f /Users/production/Documents/rvbap-external/build/CMakeScripts/ReRunCMake.make
fi

