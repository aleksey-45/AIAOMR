#!/usr/bin/env python3
"""用仓库 JSON Schema 子集校验 assessment unit manifest；只依赖标准库。

用法：
  python tools/check_manifest_schema.py
  python tools/check_manifest_schema.py assessment/P/old_man_and_sea/manifest.json
  python tools/check_manifest_schema.py --schema build/tmp/bad_schema.json

默认校验 assessment/P|V|S/<unit>/manifest.json 与 assessment/_template/manifest.json
（V 目录不存在时自动跳过）；`expected/manifest.json` 是 expected 文件清单，用的是另一种
schema，不在本工具范围。schema 读不了或含未实现关键字 → exit 2（显式报错，不静默通过）；
manifest 不合法 → exit 1 并打印 unit/路径/原因；全部通过 → exit 0。

支持的 JSON Schema 关键字：$schema/$id/title/description/default/examples/$comment/
deprecated/readOnly/writeOnly（注释忽略）、type/enum/const/required/properties/
additionalProperties/items/minItems/maxItems/minLength/maxLength/pattern/minimum/
maximum/oneOf。其它关键字（如 $ref/format/uniqueItems/allOf）显式报错。
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCHEMA = ROOT / "schemas" / "assessment" / "manifest.schema.json"
ASSESSMENT = ROOT / "assessment"
CLASSES = ("P", "V", "S")
MAX_ERRORS = 20

ANNOTATIONS = {
    "$schema",
    "$id",
    "$comment",
    "title",
    "description",
    "default",
    "examples",
    "deprecated",
    "readOnly",
    "writeOnly",
}
VALIDATION_KEYWORDS = {
    "type",
    "enum",
    "const",
    "required",
    "properties",
    "additionalProperties",
    "items",
    "minItems",
    "maxItems",
    "minLength",
    "maxLength",
    "pattern",
    "minimum",
    "maximum",
    "oneOf",
}
TYPE_NAMES = {"object", "array", "string", "integer", "number", "boolean", "null"}


class SchemaError(Exception):
    """schema 无法读取或包含本工具未实现的 JSON Schema 关键字。"""


def _join(path: str, key: object) -> str:
    if isinstance(key, str) and key.isidentifier():
        return f"{path}.{key}"
    return f"{path}[{key!r}]"


def _is_number(value: object) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def _type_ok(value: object, expected: str) -> bool:
    if expected == "object":
        return isinstance(value, dict)
    if expected == "array":
        return isinstance(value, list)
    if expected == "string":
        return isinstance(value, str)
    if expected == "integer":
        return isinstance(value, int) and not isinstance(value, bool)
    if expected == "number":
        return _is_number(value)
    if expected == "boolean":
        return isinstance(value, bool)
    if expected == "null":
        return value is None
    raise SchemaError(f"不支持的 type 值 {expected!r}")


def _type_name(value: object) -> str:
    if value is None:
        return "null"
    if isinstance(value, bool):
        return "boolean"
    if isinstance(value, int):
        return "integer"
    if isinstance(value, float):
        return "number"
    if isinstance(value, str):
        return "string"
    if isinstance(value, list):
        return "array"
    if isinstance(value, dict):
        return "object"
    return type(value).__name__


def _same(left: object, right: object) -> bool:
    """JSON 相等，但 bool 与数字不混同（Python 里 True == 1）。"""
    if isinstance(left, bool) or isinstance(right, bool):
        return type(left) is type(right) and left == right
    return left == right


def _schema_object(value: object, path: str) -> dict:
    if not isinstance(value, dict):
        raise SchemaError(f"{path}: schema 节点必须是 object，实际 {_type_name(value)}")
    return value


def check_schema_supported(schema: object, path: str = "$") -> None:
    """递归确认 schema 只用了本工具实现的关键字；不支持就抛 SchemaError。"""
    node = _schema_object(schema, path)
    for key, value in node.items():
        if key in ANNOTATIONS:
            continue
        if key not in VALIDATION_KEYWORDS:
            raise SchemaError(
                f"{_join(path, key)}: 不支持的 JSON Schema 关键字"
                "（本工具只实现子集，拒绝静默通过）"
            )
        where = _join(path, key)
        if key == "properties":
            if not isinstance(value, dict):
                raise SchemaError(f"{where}: 必须是 object")
            for name, subschema in value.items():
                check_schema_supported(subschema, f"{path}.properties.{name}")
        elif key == "items":
            check_schema_supported(value, where)
        elif key == "additionalProperties":
            if isinstance(value, dict):
                check_schema_supported(value, where)
            elif not isinstance(value, bool):
                raise SchemaError(f"{where}: 必须是 bool 或 schema object")
        elif key == "oneOf":
            if not isinstance(value, list) or not value:
                raise SchemaError(f"{where}: 必须是非空 schema 数组")
            for index, subschema in enumerate(value):
                check_schema_supported(subschema, f"{path}.oneOf[{index}]")
        elif key == "required":
            if not isinstance(value, list) or any(not isinstance(n, str) for n in value):
                raise SchemaError(f"{where}: 必须是字符串数组")
        elif key in ("minItems", "maxItems", "minLength", "maxLength"):
            if not isinstance(value, int) or isinstance(value, bool):
                raise SchemaError(f"{where}: 必须是非负整数")
        elif key in ("minimum", "maximum"):
            if not _is_number(value):
                raise SchemaError(f"{where}: 必须是数字")
        elif key == "pattern":
            if not isinstance(value, str):
                raise SchemaError(f"{where}: 必须是正则字符串")
            try:
                re.compile(value)
            except re.error as exc:
                raise SchemaError(f"{where}: 正则语法错误: {exc}") from exc
        elif key == "type":
            types = [value] if isinstance(value, str) else value
            if not isinstance(types, list) or not types:
                raise SchemaError(f"{where}: 必须是字符串或字符串数组")
            for name in types:
                if name not in TYPE_NAMES:
                    raise SchemaError(f"{where}: 不支持的 type 值 {name!r}")
        elif key == "enum" and (not isinstance(value, list) or not value):
            raise SchemaError(f"{where}: 必须是非空数组")


class Validator:
    """按本工具支持的子集做实例校验，错误信息带 JSON 路径。"""

    def errors(self, instance: object, schema: dict) -> list[str]:
        found: list[str] = []
        self._check(instance, schema, "$", found)
        return found

    def _check(self, instance: object, schema: dict, path: str, found: list[str]) -> None:
        if "type" in schema:
            types = [schema["type"]] if isinstance(schema["type"], str) else schema["type"]
            if not any(_type_ok(instance, name) for name in types):
                expected = "/".join(types)
                found.append(f"{path}: 类型应为 {expected}，实际 {_type_name(instance)}")
                return
        if "const" in schema and not _same(instance, schema["const"]):
            found.append(f"{path}: 期望 const {schema['const']!r}，实际 {instance!r}")
        if "enum" in schema and not any(_same(instance, item) for item in schema["enum"]):
            found.append(f"{path}: {instance!r} 不在 enum {schema['enum']!r} 内")
        if isinstance(instance, dict):
            self._check_object(instance, schema, path, found)
        elif isinstance(instance, list):
            self._check_array(instance, schema, path, found)
        elif isinstance(instance, str):
            self._check_string(instance, schema, path, found)
        elif _is_number(instance):
            self._check_number(instance, schema, path, found)
        if "oneOf" in schema:
            self._check_one_of(instance, schema, path, found)

    def _check_object(self, instance: dict, schema: dict, path: str,
                      found: list[str]) -> None:
        for name in schema.get("required", []):
            if name not in instance:
                found.append(f"{path}: 缺少必填字段 {name!r}")
        properties = schema.get("properties", {})
        additional = schema.get("additionalProperties", True)
        for name, value in instance.items():
            child = _join(path, name)
            if name in properties:
                self._check(value, properties[name], child, found)
            elif additional is False:
                found.append(f"{child}: 不允许的额外字段 {name!r}（additionalProperties=false）")
            elif isinstance(additional, dict):
                self._check(value, additional, child, found)

    def _check_array(self, instance: list, schema: dict, path: str,
                     found: list[str]) -> None:
        length = len(instance)
        if "minItems" in schema and length < schema["minItems"]:
            found.append(f"{path}: 数组长度 {length} < minItems {schema['minItems']}")
        if "maxItems" in schema and length > schema["maxItems"]:
            found.append(f"{path}: 数组长度 {length} > maxItems {schema['maxItems']}")
        items = schema.get("items")
        if items is not None:
            for index, value in enumerate(instance):
                self._check(value, items, f"{path}[{index}]", found)

    def _check_string(self, instance: str, schema: dict, path: str,
                      found: list[str]) -> None:
        length = len(instance)
        if "minLength" in schema and length < schema["minLength"]:
            found.append(f"{path}: 长度 {length} < minLength {schema['minLength']}")
        if "maxLength" in schema and length > schema["maxLength"]:
            found.append(f"{path}: 长度 {length} > maxLength {schema['maxLength']}")
        if "pattern" in schema and re.search(schema["pattern"], instance) is None:
            found.append(f"{path}: {instance!r} 不匹配 pattern {schema['pattern']!r}")

    def _check_number(self, instance: object, schema: dict, path: str,
                      found: list[str]) -> None:
        if "minimum" in schema and instance < schema["minimum"]:
            found.append(f"{path}: {instance} < minimum {schema['minimum']}")
        if "maximum" in schema and instance > schema["maximum"]:
            found.append(f"{path}: {instance} > maximum {schema['maximum']}")

    def _check_one_of(self, instance: object, schema: dict, path: str,
                      found: list[str]) -> None:
        matched = 0
        first_failure: list[str] | None = None
        for subschema in schema["oneOf"]:
            branch: list[str] = []
            self._check(instance, subschema, path, branch)
            if branch:
                if first_failure is None:
                    first_failure = branch
            else:
                matched += 1
        if matched == 1:
            return
        if matched == 0:
            detail = first_failure[0] if first_failure else "无分支"
            found.append(f"{path}: oneOf 没有任何分支匹配（首个分支原因：{detail}）")
        else:
            found.append(f"{path}: oneOf 匹配了 {matched} 个分支（必须恰好 1 个）")


def load_schema(path: Path) -> dict:
    try:
        text = path.read_text(encoding="utf-8")
    except OSError as exc:
        raise SchemaError(f"无法读取 schema {path}: {exc}") from exc
    try:
        schema = json.loads(text)
    except json.JSONDecodeError as exc:
        raise SchemaError(f"schema 不是合法 JSON {path}: {exc}") from exc
    if not isinstance(schema, dict):
        raise SchemaError(f"schema 根节点必须是 object: {path}")
    check_schema_supported(schema)
    return schema


def discover(root: Path) -> list[Path]:
    """默认发现的 unit manifest；_template 本身也按 unit schema 校验。"""
    found: list[Path] = []
    template = root / "_template" / "manifest.json"
    if template.is_file():
        found.append(template)
    for class_name in CLASSES:
        base = root / class_name
        if not base.is_dir():
            continue
        for unit in sorted(path for path in base.iterdir() if path.is_dir()):
            # expected/ 下是 expected 文件清单（schema 不同），不是 unit manifest。
            if unit.name == "expected":
                continue
            manifest = unit / "manifest.json"
            if manifest.is_file():
                found.append(manifest)
    return found


def display(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="按仓库 JSON Schema 子集校验 assessment unit manifest")
    parser.add_argument("--schema", default=str(SCHEMA), help="schema 路径")
    parser.add_argument("--root", default=str(ASSESSMENT), help="assessment 根目录")
    parser.add_argument("manifest", nargs="*", help="显式 manifest 路径（缺省扫描 assessment）")
    args = parser.parse_args(argv)

    try:
        schema = load_schema(Path(args.schema))
    except SchemaError as exc:
        print(f"schema error: {exc}", file=sys.stderr)
        return 2

    paths = [Path(item) for item in args.manifest] if args.manifest else discover(
        Path(args.root))
    if not paths:
        print(f"schema error: 没有找到 manifest（root={args.root}）", file=sys.stderr)
        return 2

    validator = Validator()
    invalid = 0
    for path in paths:
        label = display(path)
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError) as exc:
            invalid += 1
            print(f"INVALID {label}: 读不了 manifest: {exc}")
            continue
        errors = validator.errors(data, schema)
        if not errors:
            print(f"ok      {label}")
            continue
        invalid += 1
        print(f"INVALID {label}")
        for error in errors[:MAX_ERRORS]:
            print(f"  {error}")
        if len(errors) > MAX_ERRORS:
            print(f"  ... 另有 {len(errors) - MAX_ERRORS} 个错误未打印")

    print(f"summary: {len(paths) - invalid}/{len(paths)} manifests valid")
    return 1 if invalid else 0


if __name__ == "__main__":
    sys.exit(main())
