#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Validates a CycloneDX 1.5 JSON SBOM against the official schema
(cyclonedx-python-lib). usage: sbom-validate.py SBOM.json"""
import sys
from cyclonedx.schema import SchemaVersion
from cyclonedx.validation.json import JsonStrictValidator

err = JsonStrictValidator(SchemaVersion.V1_5).validate_str(open(sys.argv[1], encoding='utf-8').read())
if err:
    print('SBOM INVALID:', err)
    sys.exit(1)
print('SBOM valid (CycloneDX 1.5, strict)')
