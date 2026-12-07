#!/bin/sh
# Mac から UTM 上の Haiku へ M88M を転送する。
#
#   scripts/deploy_haiku.sh setup        初回のみ: SSH 鍵を Haiku に登録する
#   scripts/deploy_haiku.sh [options]    CI の Haiku ビルドを取得して転送する
#
# options:
#   --run ID      取得する GitHub Actions の run ID（既定: main の最新成功）
#   --branch B    最新成功 run を探すブランチ（既定: main）
#   --launch      転送後に Haiku 上で起動する
#
# 環境変数:
#   HAIKU_HOST    接続先（既定: user@192.168.64.42）
#   HAIKU_DEST    Haiku 側の配置先（既定: /boot/home/apps/M88M）
set -eu

HAIKU_HOST="${HAIKU_HOST:-user@192.168.64.42}"
HAIKU_DEST="${HAIKU_DEST:-/boot/home/apps/M88M}"
KEY="$HOME/.ssh/id_haiku"
SSH_OPTS="-i $KEY -o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=5"
WORKFLOW="build-haiku.yml"
ARTIFACT="m88m-haiku-x64-app"

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

hssh() { ssh $SSH_OPTS "$HAIKU_HOST" "$@"; }

setup() {
    [ -f "$KEY" ] || ssh-keygen -t ed25519 -N "" -C "m88m-deploy" -f "$KEY"

    if ssh $SSH_OPTS -o BatchMode=yes "$HAIKU_HOST" true 2>/dev/null; then
        echo "SSH 鍵は登録済みです。"
        return
    fi

    # Haiku から見た Mac の IP（UTM 共有ネットワークのゲートウェイ）
    host_ip="${HAIKU_HOST#*@}"
    iface="$(route -n get "$host_ip" | awk '/interface:/{print $2}')"
    mac_ip="$(ifconfig "$iface" | awk '/inet /{print $2; exit}')"
    port=8765
    tmp="$(mktemp -d)"
    cp "$KEY.pub" "$tmp/k"

    echo "Haiku の Terminal で次の 1 行を実行してください（実行後この画面で Enter）:"
    echo
    echo "  mkdir -p ~/config/settings/ssh && curl -s http://$mac_ip:$port/k >> ~/config/settings/ssh/authorized_keys && chmod 700 ~/config/settings/ssh && chmod 600 ~/config/settings/ssh/authorized_keys"
    echo
    python3 -m http.server "$port" --bind "$mac_ip" --directory "$tmp" >/dev/null 2>&1 &
    srv=$!
    trap 'kill $srv 2>/dev/null; rm -rf "$tmp"' EXIT
    read -r _

    if ssh $SSH_OPTS -o BatchMode=yes "$HAIKU_HOST" true; then
        echo "SSH 鍵の登録に成功しました。"
    else
        echo "まだ鍵で接続できません。Haiku 側の sshd_config の AuthorizedKeysFile を確認してください。" >&2
        exit 1
    fi
}

deploy() {
    run_id="" branch="main" launch=0
    while [ $# -gt 0 ]; do
        case "$1" in
            --run) run_id="$2"; shift 2 ;;
            --branch) branch="$2"; shift 2 ;;
            --launch) launch=1; shift ;;
            *) echo "unknown option: $1" >&2; exit 2 ;;
        esac
    done

    cd "$PROJECT_ROOT"
    if [ -z "$run_id" ]; then
        run_id="$(gh run list --workflow "$WORKFLOW" --branch "$branch" --status success -L 1 --json databaseId -q '.[0].databaseId')"
        [ -n "$run_id" ] || { echo "$branch に成功した $WORKFLOW の run がありません。" >&2; exit 1; }
    fi
    run_sha="$(gh run view "$run_id" --json headSha -q .headSha)"
    echo "run $run_id ($(echo "$run_sha" | cut -c1-7): $(git log -1 --format=%s "$run_sha" 2>/dev/null || echo '?'))"
    if [ "$run_sha" != "$(git rev-parse HEAD)" ]; then
        echo "注意: 手元の HEAD ($(git rev-parse --short HEAD)) とは別のコミットのビルドです。"
    fi

    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT
    gh run download "$run_id" -n "$ARTIFACT" -D "$tmp"

    arch="$(hssh uname -m)"
    [ "$arch" = "x86_64" ] || { echo "Haiku が $arch です。CI ビルドは x86_64 用のため動きません。" >&2; exit 1; }

    if ! hssh 'ls /boot/system/lib/libSDL2-2.0.so* >/dev/null 2>&1'; then
        echo "libsdl2 をインストールします..."
        hssh 'pkgman install -y libsdl2'
    fi

    # 起動中の m88m を kill すると Mesa のシェーダーキャッシュが壊れて次の起動で
    # クラッシュすることがあるので、止めずに中断する
    if hssh "ps | awk '\$1 ~ /m88m\$/ {f=1} END {exit !f}'"; then
        echo "Haiku 上で M88M が起動中です。終了してから再実行してください。" >&2
        exit 1
    fi

    echo "$HAIKU_HOST:$HAIKU_DEST へ転送します..."
    hssh "mkdir -p '$HAIKU_DEST'"
    # macOS の tar が付ける ._* ファイルと拡張属性を送らない
    (cd "$tmp" && COPYFILE_DISABLE=1 tar --no-xattrs --no-mac-metadata -cf - *) \
        | hssh "cd '$HAIKU_DEST' && tar -xmof - && chmod +x m88m && mimeset -f m88m"
    echo "完了: $HAIKU_DEST/m88m"

    if [ "$launch" = 1 ]; then
        # stdin も閉じないと ssh が戻らない
        # 起動後は VM の CPU が埋まり新規 SSH が通りにくいので、確認まで同じセッションで行う
        if hssh "cd '$HAIKU_DEST' && nohup ./m88m </dev/null >/tmp/m88m.log 2>&1 & sleep 3; ps | awk '\$1 ~ /m88m\$/ {f=1} END {exit !f}' || { cat /tmp/m88m.log; exit 1; }"; then
            echo "Haiku 上で起動しました。"
        else
            echo "起動に失敗しました（上のログを参照）。" >&2
            exit 1
        fi
    fi
}

case "${1:-}" in
    setup) setup ;;
    *) deploy "$@" ;;
esac
