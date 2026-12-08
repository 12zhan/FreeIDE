"""Validate FreeIDE plugin registry metadata and generate the static Pages index."""

import argparse
import json
from pathlib import Path
import re
from urllib.parse import urlsplit

from jsonschema import Draft202012Validator


REGISTRY = Path(__file__).resolve().parents[2] / "registry"
MAX_INDEX_BYTES = 1024 * 1024
DNS_LABEL = r"[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?"
DNS_HOST = re.compile(rf"(?:{DNS_LABEL}\.)*{DNS_LABEL}\.?", re.IGNORECASE | re.ASCII)


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate JSON property: {key!r}")
        result[key] = value
    return result


def invalid_constant(value):
    raise ValueError(f"Invalid JSON constant: {value}")


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_object,
                      parse_constant=invalid_constant)


def validate_url(url, field):
    # The schema restricts URL characters. Check host and port structure before using
    # the parsed path, since urlsplit does not validate most of the authority itself.
    try:
        parts = urlsplit(url)
        port = parts.port
    except ValueError as error:
        raise ValueError(f"{field}: malformed URL authority or port") from error
    if (not parts.hostname or "@" in parts.netloc or parts.netloc.endswith(":") or
            (port is not None and port == 0) or not DNS_HOST.fullmatch(parts.hostname) or
            len(parts.hostname.rstrip(".")) > 253 or re.search(r"%(?![0-9A-Fa-f]{2})", url)):
        raise ValueError(f"{field}: expected an HTTPS URL with a valid hostname and no credentials")


def version_key(version):
    return tuple(map(int, version.split(".")))


def build_index(source):
    data = read_json(source)
    schema = read_json(REGISTRY / "plugins.schema.json")
    Draft202012Validator.check_schema(schema)
    error = next(Draft202012Validator(schema).iter_errors(data), None)
    if error is not None:
        raise ValueError(f"{error.json_path}: {error.message}")
    if type(data["schema_version"]) is not int:
        raise ValueError("$.schema_version: expected the integer 1")

    releases = set()
    for index, release in enumerate(data["plugins"]):
        field = f"$.plugins[{index}]"
        identity = (release["id"], release["version"])
        if identity in releases:
            raise ValueError(f"{field}: duplicate plugin release {identity}")
        releases.add(identity)
        validate_url(release["repository"], f"{field}.repository")

        artifacts = set()
        for artifact_index, artifact in enumerate(release["artifacts"]):
            artifact_field = f"{field}.artifacts[{artifact_index}]"
            compatibility = (artifact["target"], artifact["host_version"], artifact["cpp_abi"])
            if compatibility in artifacts:
                raise ValueError(f"{artifact_field}: duplicate artifact for {compatibility}")
            artifacts.add(compatibility)
            validate_url(artifact["url"], f"{artifact_field}.url")

        release["artifacts"].sort(key=lambda item: (item["target"], version_key(item["host_version"]), item["cpp_abi"]))
    data["plugins"].sort(key=lambda item: (item["id"], version_key(item["version"])))
    contents = (json.dumps(data, ensure_ascii=False, sort_keys=True, indent=2) + "\n").encode("utf-8")
    if len(contents) > MAX_INDEX_BYTES:
        raise ValueError(f"Generated plugin registry exceeds {MAX_INDEX_BYTES} bytes")
    return contents


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=REGISTRY / "plugins.json")
    parser.add_argument("--output", type=Path, help="write this file after validation")
    args = parser.parse_args()

    try:
        contents = build_index(args.source)
        if args.output is not None:
            if args.output.resolve() == args.source.resolve():
                raise ValueError("--output must differ from --source")
            args.output.write_bytes(contents)
    except (OSError, ValueError) as error:
        parser.exit(1, f"Registry error: {error}\n")


if __name__ == "__main__":
    main()
