#include <sqlite3.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
using namespace std;
namespace fs = std::filesystem;
using Row = vector<string>;
using Rows = vector<Row>;
sqlite3* db = nullptr;

using Statement = unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

void check(int code) {
    if (code != SQLITE_OK) throw runtime_error(sqlite3_errmsg(db));
}

Statement prepare(const string& query, const Row& values = {}) {
    sqlite3_stmt* raw = nullptr;
    check(sqlite3_prepare_v2(db, query.c_str(), -1, &raw, nullptr));
    Statement statement(raw, sqlite3_finalize);
    int i = 1;
    for (const string& value : values)
        check(sqlite3_bind_text(raw, i++, value.c_str(), -1, SQLITE_TRANSIENT));
    return statement;
}

bool nextRow(sqlite3_stmt* statement) {
    int code = sqlite3_step(statement);
    if (code == SQLITE_ROW) return true;
    if (code == SQLITE_DONE) return false;
    throw runtime_error(sqlite3_errmsg(db));
}

Rows sql(const string& query, const Row& values = {}) {
    auto statement = prepare(query, values);
    Rows result;
    while (nextRow(statement.get())) {
        Row row;
        for (int col = 0; col < sqlite3_column_count(statement.get()); ++col) {
            auto text = sqlite3_column_text(statement.get(), col);
            row.push_back(text ? reinterpret_cast<const char*>(text) : "");
        }
        result.push_back(row);
    }
    return result;
}

//печатает составляющие материала, а для каждой из них вызывает саму себя
void pokazatDerevo(const string& imya, const string& otstup, set<string>& put) {
    if (put.count(imya)) throw runtime_error("Цикл в составе: " + imya);
    put.insert(imya);

    Rows deti = sql("SELECT child_materials_name FROM materialChildren "
                    "WHERE parent_materials_name = ? ORDER BY childRoles_id", {imya});
    // если составляющих нет, цикл не выполнится и рекурсия остановится
    for (size_t i = 0; i < deti.size(); ++i) {
        string vetka = "├── ";
        string prodolzhenie = "│   ";
        if (i + 1 == deti.size()) {  // последняя ветка
            vetka = "└── ";
            prodolzhenie = "    ";
        }
        cout << otstup << vetka << deti[i][0] << '\n';
        pokazatDerevo(deti[i][0], otstup + prodolzhenie, put);  // рекурсивный вызов
    }
    put.erase(imya);
}

void showMaterial(const string& name) {
    auto material = sql(R"(
        SELECT m.id, COALESCE(s.user_name, m.symmetries_name), m.description
        FROM materials m
        LEFT JOIN symmetries s ON s.name = m.symmetries_name
        WHERE m.id = ?
    )", {name});
    if (material.empty()) {
        auto available = sql("SELECT id FROM materials ORDER BY id LIMIT 10");
        if (available.empty()) throw runtime_error("В этой базе пока нет материалов.");
        string message = "Материал «" + name + "» не найден. Доступные имена (до 10):";
        for (const Row& row : available) message += "\n  " + row[0];
        throw runtime_error(message);
    }

    const Row& info = material[0];
    cout << "Материал: " << info[0] << '\n'
         << "Симметрия: " << (info[1].empty() ? "не указана" : info[1]) << '\n'
         << "Описание: " << (info[2].empty() ? "не указано" : info[2]) << '\n';

    auto children = sql(R"(
        SELECT c.child_materials_name, c.childRoles_id, COALESCE(m.user_name, c.models_name)
        FROM materialChildren c
        LEFT JOIN models m ON m.name = c.models_name
        WHERE c.parent_materials_name = ?
        ORDER BY c.childRoles_id
    )", {name});
    cout << "\nСоставляющие (" << children.size() << ")\n";
    for (const Row& child : children)
        cout << "  • " << child[0] << "  |  роль " << child[1] << "  |  модель: "
             << (child[2].empty() ? "не указана" : child[2]) << '\n';

    cout << "\nДерево состава\n" << info[0] << '\n';
    set<string> put;
    pokazatDerevo(info[0], "", put);

    auto models = sql(R"(
        SELECT COALESCE(m.user_name, p.models_name) FROM propertiesSet p
        JOIN models m ON m.name = p.models_name
        WHERE p.materials_name = ? ORDER BY p.models_name
    )", {name});
    cout << "\nМодели (" << models.size() << ")\n";
    for (const Row& model : models) cout << "  • " << model[0] << '\n';

    auto properties = sql(R"(
        SELECT p.user_name, trim(p.unit), v.minValue, v.maxValue, v.steps
        FROM propertyValueScalar v
        JOIN properties p ON p.name = v.properties_name
        WHERE v.materials_name = ? ORDER BY v.properties_name
    )", {name});
    cout << "\nСкалярные характеристики (" << properties.size() << ")\n";
    for (const Row& p : properties) {
        cout << "  • " << p[0];
        if (!p[1].empty()) cout << " (" << p[1] << ")";
        cout << "\n    Минимум: " << p[2] << "  |  Максимум: " << (p[3].empty() ? "—" : p[3])
             << "  |  Шагов: " << (p[4].empty() ? "—" : p[4]) << '\n';
    }
}

Row wanted;       // все материалы дерева: сначала составляющие, потом родители
Row dobavlennye;  // только те, которых не было в базе-приёмнике
set<string> visited, active;
void collect(const string& name) {
    if (visited.count(name)) return;
    if (active.count(name)) throw runtime_error("Цикл в составе: " + name);
    if (sql("SELECT id FROM src.materials WHERE id=?", {name}).empty())
        throw runtime_error("В источнике нет материала «" + name + "»");
    active.insert(name);
    auto children = sql("SELECT child_materials_name FROM src.materialChildren "
                        "WHERE parent_materials_name=? ORDER BY childRoles_id", {name});
    for (const Row& child : children) collect(child[0]);
    active.erase(name);
    visited.insert(name);
    wanted.push_back(name);
    // материал мог уже быть в приёмнике, но его составляющие всё равно проверены выше
    if (sql("SELECT id FROM main.materials WHERE id=?", {name}).empty())
        dobavlennye.push_back(name);
}

struct Batch {
    string table, key, tuples;
    vector<shared_ptr<sqlite3_value>> data;
    int count = 0;

    Batch(string t, string k = "materials_name") : table(t), key(k) {}

    void read(const string& selection) {
        auto query = prepare(selection + " SELECT s.* FROM src." + table +
            " AS s JOIN chosen c ON s." + key + "=c.id ORDER BY c.seq, s.rowid", wanted);
        while (nextRow(query.get())) {
            if (count > 0) tuples += ",";
            tuples += "(";
            for (int i = 0; i < sqlite3_column_count(query.get()); ++i) {
                if (i > 0) tuples += ",";
                tuples += "?";
                auto value = sqlite3_value_dup(sqlite3_column_value(query.get(), i));
                if (!value) throw bad_alloc();
                data.emplace_back(value, sqlite3_value_free);
            }
            tuples += ")";
            ++count;
        }
    }

    void insert() {
        if (count == 0) return;
        if (data.size() > static_cast<size_t>(sqlite3_limit(db, SQLITE_LIMIT_VARIABLE_NUMBER, -1)))
            throw runtime_error("Превышен лимит параметров SQLite при вставке в " + table);
        auto query = prepare("INSERT INTO main." + table + " VALUES " + tuples +
                             " ON CONFLICT DO NOTHING");
        int i = 1;
        for (const auto& value : data)
            check(sqlite3_bind_value(query.get(), i++, value.get()));
        nextRow(query.get());  // один запуск INSERT для всей таблицы
    }
};

void copyMaterial(const string& source, const string& name) {
    sql("ATTACH DATABASE ? AS src", {source});
    collect(name);
    if (wanted.empty()) return;

    string selection = "WITH chosen(seq,id) AS (VALUES ";
    for (size_t i = 0; i < wanted.size(); ++i) {
        if (i > 0) selection += ",";
        selection += "(" + to_string(i) + ",?)";
    }
    selection += ")";

    vector<Batch> tables = {
        {"materials", "id"}, {"materialChildren", "parent_materials_name"},
        {"propertiesSet"}, {"propertyValueScalar"}, {"propertiesDirections"},
        {"directionParameters"}, {"nodes"}, {"coefficients"}
    };
    for (Batch& t : tables) t.read(selection);  // сначала собираем все данные
    for (Batch& t : tables) t.insert();         // затем записываем их по порядку
}

void help() {
    cout << R"(Работа с материалами SQLite

  ./lab show   БАЗА "Имя"                     Показать один материал
  ./lab copy   ОТКУДА КУДА "Имя"              Скопировать вместе с составом
  ./lab create БАЗА "Имя" "Описание"          Создать материал
  ./lab edit   БАЗА "Имя" "Новое описание"    Изменить описание
  ./lab delete БАЗА "Имя"                     Удалить материал и связанные строки
  ./lab help                                  Справка

Примеры
  ./lab show local.db "1D Композит"
  ./lab copy local.db task.db "Тканевый эпоксидный стеклопластик"
  ./lab show task.db "Тканевый эпоксидный стеклопластик"

Имена с пробелами заключайте в кавычки. Базы и программу готовит bash start.sh.
)";
}

string databasePath(const string& file) {
    auto path = fs::absolute(file).lexically_normal();
    if (!fs::is_regular_file(path))
        throw runtime_error("Не найдена база " + path.string() +
                            "\nПерейдите в папку проекта и выполните bash start.sh.");
    return path.string();
}

int main(int argc, char* argv[]) {
    string command = argc > 1 ? argv[1] : "help";
    if (command == "help" || command == "--help" || command == "-h") {
        help();
        return 0;
    }
    bool valid = (command == "show"   && argc == 4) ||
                 (command == "create" && argc == 5) ||
                 (command == "edit"   && argc == 5) ||
                 (command == "delete" && argc == 4) ||
                 (command == "copy"   && argc == 5);
    if (!valid) {
        cerr << "Проверьте команду и количество аргументов.\n";
        help();
        return 1;
    }

    try {
        bool copy = command == "copy";
        bool view = command == "show";
        string file = databasePath(copy ? argv[3] : argv[2]);
        string name = copy ? argv[4] : argv[3];
        if (name.find_first_not_of(" \t\r\n") == string::npos)
            throw runtime_error("Укажите имя материала");
        auto templates = fs::absolute(argv[0]).parent_path() / "bases";
        if (!view && fs::is_directory(templates) && fs::equivalent(fs::canonical(file).parent_path(), templates))
            throw runtime_error("В bases хранятся шаблоны. Используйте local.db или task.db.");

        int mode = view ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE;
        if (sqlite3_open_v2(file.c_str(), &db, mode, nullptr) != SQLITE_OK)
            throw runtime_error("Не удалось открыть " + file);
        sql("PRAGMA foreign_keys=ON");
        sql("PRAGMA trusted_schema=OFF");
        sql("BEGIN");
        if (sql("SELECT name FROM sqlite_master WHERE type='table' AND name='materials'").empty())
            throw runtime_error("В базе нет таблицы materials: " + file);
        if (view) {
            showMaterial(name);
        } else if (copy) {
            string source = databasePath(argv[2]);
            if (fs::equivalent(source, file))
                throw runtime_error("Для копирования нужны две разные базы");
            copyMaterial(source, name);
        } else if (command == "create") {
            sql("INSERT INTO materials(id, description) VALUES (?, ?)", {name, argv[4]});
        } else if (command == "edit") {
            sql("UPDATE materials SET description=? WHERE id=?", {argv[4], name});
        } else if (command == "delete") {
            sql("DELETE FROM materials WHERE id=?", {name});
        }

        if (!view && !copy && sqlite3_changes(db) == 0)
            throw runtime_error("Материал не найден: " + name);
        if (!view && !sql("PRAGMA main.foreign_key_check").empty())
            throw runtime_error("Обнаружена нарушенная ссылка между таблицами");
        sql("COMMIT");  // фиксируем изменения только при успешном завершении всей операции
        if (copy) {
            cout << "Добавлено материалов: " << dobavlennye.size() << '\n';
            for (const string& id : dobavlennye) cout << "  • " << id << '\n';
        } else if (!view) {
            cout << "Готово: " << command << " — " << name << '\n';
        }
    } catch (const exception& error) {
        if (db && !sqlite3_get_autocommit(db)) sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
        cerr << "Ошибка: " << error.what() << '\n';
        sqlite3_close(db);
        return 1;
    }
    sqlite3_close(db);
}
