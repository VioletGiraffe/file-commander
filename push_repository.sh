#!/bin/sh

# A subrepo on no branch is at the revision its parent pins: it has nothing to push
git submodule foreach --recursive "git symbolic-ref -q HEAD >/dev/null || exit 0; git push"
git push