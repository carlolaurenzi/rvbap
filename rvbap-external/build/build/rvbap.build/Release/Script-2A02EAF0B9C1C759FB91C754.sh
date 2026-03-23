#!/bin/sh
set -e
if test "$CONFIGURATION" = "Debug"; then :
  cd /Users/production/Documents/rvbap-external/build
  cp "/Users/production/Documents/Max 9/Packages/max-sdk-main/source/max-sdk-base/script/PkgInfo" /Users/production/Documents/rvbap-external/source/rvbap/../../../externals/rvbap.mxo/Contents/PkgInfo
  cd /Users/production/Documents/rvbap-external/build
  codesign -s - -f --deep /Users/production/Documents/externals/rvbap.mxo 2>/dev/null
fi
if test "$CONFIGURATION" = "Release"; then :
  cd /Users/production/Documents/rvbap-external/build
  cp "/Users/production/Documents/Max 9/Packages/max-sdk-main/source/max-sdk-base/script/PkgInfo" /Users/production/Documents/rvbap-external/source/rvbap/../../../externals/rvbap.mxo/Contents/PkgInfo
  cd /Users/production/Documents/rvbap-external/build
  codesign -s - -f --deep /Users/production/Documents/externals/rvbap.mxo 2>/dev/null
fi
if test "$CONFIGURATION" = "MinSizeRel"; then :
  cd /Users/production/Documents/rvbap-external/build
  cp "/Users/production/Documents/Max 9/Packages/max-sdk-main/source/max-sdk-base/script/PkgInfo" /Users/production/Documents/rvbap-external/source/rvbap/../../../externals/rvbap.mxo/Contents/PkgInfo
  cd /Users/production/Documents/rvbap-external/build
  codesign -s - -f --deep /Users/production/Documents/externals/MinSizeRel/rvbap.mxo 2>/dev/null
fi
if test "$CONFIGURATION" = "RelWithDebInfo"; then :
  cd /Users/production/Documents/rvbap-external/build
  cp "/Users/production/Documents/Max 9/Packages/max-sdk-main/source/max-sdk-base/script/PkgInfo" /Users/production/Documents/rvbap-external/source/rvbap/../../../externals/rvbap.mxo/Contents/PkgInfo
  cd /Users/production/Documents/rvbap-external/build
  codesign -s - -f --deep /Users/production/Documents/externals/RelWithDebInfo/rvbap.mxo 2>/dev/null
fi

