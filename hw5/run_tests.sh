#!/bin/bash
# Запуск из Linux: make test
set -eu
cd "$(dirname "$0")"
ip=${IP:-127.0.0.1}
port=${PORT:-18528}
tmp=$(mktemp -d)
cleanup() {
    local pid
    for pid in $(jobs -pr); do kill -TERM "$pid" 2>/dev/null || true; done
    wait
    rm -f "$tmp"/*.log
    rmdir "$tmp"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
await() {
    for ((i=0; i<250; i++)); do
        if grep -q "$1" "$tmp/$2.log" 2>/dev/null; then return; fi
        sleep .02
    done
    echo "Не дождались '$1' в $2"
    tail "$tmp/$2.log"
    exit 1
}
start() {
    local cfg=$1
    shift
    : > "$tmp/server.log"
    ./server "$ip" "$port" -c "tests/$cfg.cfg" "$@" > "$tmp/server.log" &
    server=$!
    await 'Сервер готов' server
}
shore() {
    ./shore "$ip" "$port" "$1" > "$tmp/$1.log" &
    client=$!
}
watcher() {
    ./observer "$ip" "$port" > "$tmp/$1.log" &
    observer=$!
    await 'Подключение принято' "$1"
}
finish() {
    await 'Сервер завершен' server
    wait "$server"
    for pid in "$@"; do wait "$pid"; done
}

# Базовый вариант без общего вывода
start basic delay_ms=0
shore left
left=$client
shore right
finish "$left" "$client"
grep -q 'Приехала машина.*левый берег' "$tmp/left.log"
grep -q 'Приехала машина.*правый берег' "$tmp/right.log"
if grep -q 'Приехала машина.*правый берег' "$tmp/left.log" ||
   grep -q 'Итоги:' "$tmp/server.log"; then exit 1; fi
echo '[OK] раздельный вывод'

for t in basic lookahead emergency one_side trips_limit; do
    start "$t" delay_ms=0
    watcher "$t"
    shore left
    left=$client
    if [ "$t" = one_side ]; then
        finish "$left" "$observer"
    else
        shore right
        finish "$left" "$client" "$observer"
    fi
    log="$tmp/$t.log"
    if grep -q 'НАРУШЕНИЕ' "$log"; then exit 1; fi
    if [ "$t" = trips_limit ]; then
        grep -q '^Рейсов: 4 ' "$log"
        grep -q '^Не перевезено: [1-9]' "$log"
    else
        grep -q '^Не перевезено: 0 ' "$log"
    fi
    echo "[OK] $t"
    grep -E '^Рейсов:|^Перевезено машин:|^Не перевезено:|^Среднее ожидание:' "$log"
    if [ "$t" = lookahead ]; then grep -m1 'Диспетчер пропустил' "$log" || true; fi
done

# Отключаем одного наблюдателя и по очереди оба берега.
start unlimited delay_ms=12 arr_min=1 arr_max=1 seed=28
watcher first
first=$observer
watcher second
shore left
left=$client
shore right
right=$client
await 'Отправление' second
kill -INT "$observer"
wait "$observer"
watcher again
await 'Состояние:' again
grep -m1 'Состояние:' "$tmp/again.log"
kill -TERM "$left"
wait "$left"
shore left
left=$client
await 'Приехала машина' left
kill -KILL "$right"
wait "$right" 2>/dev/null || true
shore right
right=$client
await 'Приехала машина' right
await 'Выгрузили' again
kill -INT "$server"
finish "$left" "$right" "$first" "$observer"
for f in first again left right; do grep -q 'Сервер завершён' "$tmp/$f.log"; done
grep '^Перевезено машин:' "$tmp/again.log"
grep '^Не перевезено:' "$tmp/again.log"
diff <(sed -n '/^Итоги:/,$p' "$tmp/first.log") <(sed -n '/^Итоги:/,$p' "$tmp/again.log")
echo '[OK] перезапуск наблюдателя и обоих берегов, остановка всех клиентов'

rc=0
./server "$ip" "$port" -c tests/invalid.cfg 2>/dev/null || rc=$?
[ "$rc" = 2 ]
echo '[OK] invalid'
