#!/bin/bash
# Запуск через bash start.sh demo. Для проверки берём только временные базы.
set -eu
cd "$(dirname "$0")"
if [ ! -x ./lab ] || [ main.cpp -nt ./lab ]; then bash start.sh; fi
app="$PWD/lab"
tmp=$(mktemp -d)
trap 'rm -f "$tmp/local.db" "$tmp/task.db"; rmdir "$tmp"' EXIT
cp bases/Local.db "$tmp/local.db"
cp bases/Local.db "$tmp/task.db"
cd "$tmp"

echo "1. Очищаем материалы во временной копии. Рабочие базы не меняются."
sqlite3 -bail task.db 'PRAGMA foreign_keys=ON; DELETE FROM materials;'
for table in materials materialChildren propertiesSet propertyValueScalar \
             propertiesDirections directionParameters nodes coefficients; do
    count=$(sqlite3 -readonly task.db "SELECT count(*) FROM $table;")
    printf '  %-24s %s\n' "$table" "$count"
    if [ "$count" != 0 ]; then echo "Таблица не пуста"; exit 1; fi
done

echo "2. Копируем один материал вместе с компонентами."
echo './lab copy local.db task.db "Тканевый эпоксидный стеклопластик"'
"$app" copy local.db task.db "Тканевый эпоксидный стеклопластик"

echo "3. Сравниваем данные в обоих направлениях. Справа указано число строк."
tables=$(sqlite3 -readonly local.db "SELECT name FROM sqlite_master
    WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name;")
total=0
for table in $tables; do
    result=$(sqlite3 -readonly -bail task.db "
        ATTACH 'local.db' AS src;
        SELECT CASE WHEN
            (SELECT count(*) FROM src.$table) = (SELECT count(*) FROM main.$table)
            AND NOT EXISTS (SELECT * FROM src.$table EXCEPT SELECT * FROM main.$table)
            AND NOT EXISTS (SELECT * FROM main.$table EXCEPT SELECT * FROM src.$table)
        THEN 'OK' ELSE 'РАЗЛИЧИЯ' END, count(*) FROM main.$table;")
    printf '  %-28s %s\n' "$table" "${result#*|}"
    if [ "${result%|*}" != "OK" ]; then echo "Различия в $table"; exit 1; fi
    total=$((total + 1))
done
if [ "$total" != 22 ]; then echo "Ожидалось 22 таблицы"; exit 1; fi
bad=$(sqlite3 -readonly task.db 'PRAGMA foreign_key_check;')
if [ -n "$bad" ]; then echo "Нарушены связи: $bad"; exit 1; fi
echo "Совпадение данных: $total из 22 таблиц. Внешние ключи в порядке."

echo "4. Повторяем копирование. Ожидается 0 новых материалов."
again=$("$app" copy local.db task.db "Тканевый эпоксидный стеклопластик")
echo "$again"
if [ "$again" != "Добавлено материалов: 0" ]; then exit 1; fi
echo "Проверка завершена. Рабочая task.db не изменилась."
