#!/bin/bash
set -eu
cd "$(dirname "$0")"

# Сборка для Mac. Повторно собираем только при изменении исходника.
if [ ! -x ./lab ] || [ main.cpp -nt ./lab ]; then
    c++ -std=c++17 main.cpp -lsqlite3 -o lab
fi

# Рабочие файлы пользователя сохраняем между запусками.
if [ ! -e local.db ]; then cp bases/Local.db local.db; fi
if [ ! -e task.db ]; then cp bases/Task.db task.db; fi

if [ "${1:-}" = "demo" ]; then
    bash demo.sh
elif [ "$#" -gt 0 ]; then
    ./lab "$@"
else
    echo "Программа готова. Базы находятся здесь:"
    echo "  $PWD/local.db"
    echo "  $PWD/task.db"
    echo "Если терминал открыт в другой папке, выполните:"
    printf '  cd %q\n' "$PWD"
    echo 'Показать материал:  ./lab show local.db "1D Композит"'
    echo 'Проверить копирование на временных базах:  bash start.sh demo'
    echo 'Все команды:  ./lab help'
fi
