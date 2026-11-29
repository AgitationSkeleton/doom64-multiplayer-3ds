"""Patcher / release version (semver). The single source of truth: scripts/release.py bumps it, the
release workflow checks that the pushed tag matches it, and the patcher writes it into the ROM's MPINFO."""
VERSION = "1.0.1"
