#!/usr/bin/env bash
# Run from the repository root after downloading both GitHub Actions artifacts.
set -euo pipefail

tag="${GITHUB_REF_NAME:?Missing release tag}"
commit=$(git rev-parse HEAD)
[[ $(git rev-parse "refs/tags/$tag^{commit}") == "$commit" ]] || {
  echo "标签 $tag 与当前构建提交不一致" >&2
  exit 1
}

mkdir release
for board in core supermini; do
  artifact="artifacts/esp32-sync-$board"
  package="dist/$board/production"
  manifest="$artifact/$package/manifest.json"
  python3 scripts/verify_package.py "$artifact/$package" "$board" production
  info=$(jq -er '[.version, .idf] | join(" ")' "$manifest")
  if [[ "$board" == core ]]; then
    read -r version idf <<< "$info"
  elif [[ "$info" != "$version $idf" ]]; then
    echo '两块板的固件版本或 ESP-IDF 版本不一致' >&2
    exit 1
  fi
  (cd "$artifact" && zip -qr -MM "../../release/esp32-sync-$board.zip" LICENSE "$package")
done
(cd release && sha256sum *.zip > SHA256SUMS)

repo="$GITHUB_SERVER_URL/$GITHUB_REPOSITORY"
previous=$(git describe --tags --abbrev=0 HEAD^ 2>/dev/null || true)
{
  printf 'ESP32 SYNC `%s` 包含两款 ESP32-C3 开发板的生产固件。应用版本为 `%s`，使用 ESP-IDF `%s` 构建。\n' "$tag" "$version" "$idf"
  echo
  if [[ $(git cat-file -t "refs/tags/$tag") == tag ]]; then
    git for-each-ref --format='## %(contents:subject)%0a%0a%(contents:body)' "refs/tags/$tag"
    echo
  fi
  echo '## 本版变更'
  echo
  if [[ -n "$previous" ]]; then
    base=$(git rev-parse "refs/tags/$previous^{commit}")
    printf '与 `%s` 相比的[完整变更](%s/compare/%s...%s)（下列最多展示 50 条提交）。\n' "$previous" "$repo" "$base" "$commit"
    range="$base..$commit"
  else
    echo '首次发布，以下列出最近的提交（最多 50 条）。'
    range="$commit"
  fi
  echo
  git log -50 --format='- %s (`%h`)' "$range" --
  echo
  cat <<'EOF'
## 固件下载与烧录

| 固件包 | 适用开发板 |
| --- | --- |
| `esp32-sync-core.zip` | 合宙 CORE ESP32-C3 经典版，外置 Flash |
| `esp32-sync-supermini.zip` | ESP32-C3 SuperMini |

请按板型下载，使用 `SHA256SUMS` 校验压缩包。升级时按 `manifest.json` 分段烧录以保留 NVS 配置。**从 0x0 写入合并镜像会覆盖 NVS。**

主机测试、HTTP 测试、双板编译和 IRAM 检查均已通过。自动构建未进行实物验收。

EOF
  echo "[对应源码]($repo/tree/$commit) · [烧录教程]($repo/blob/$commit/docs/BUILD_AND_DEPLOY.md) · [AGPL-3.0]($repo/blob/$commit/LICENSE)"
} > release/notes.md
