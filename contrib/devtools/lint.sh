#!/usr/bin/env sh

 printf '%s\0' src/* | xargs -0 -n1 -P"$(nproc)" clang-tidy -p build
