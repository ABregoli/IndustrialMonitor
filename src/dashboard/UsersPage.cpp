#include <algorithm>

#include "core/Time.h"
#include "dashboard/Pages.h"

namespace im::dashboard {
using ui::Theme;

UsersPage::UsersPage(UiContext& ctx) : Page(ctx) {
    add(listCard_ = new ui::CustomCard(0, 0, 100, 100, "Utenti"));
    listCard_->add(table_ = new ui::CustomTable({{"Nome", 2}, {"Nome utente", 1.3}, {"Ruolo", 1.4}, {"Stato", 1}, {"Ultimo accesso", 1.4}}));
    table_->setEmptyText("Nessun utente");
    table_->onRow = [this](std::int64_t id) { edit(static_cast<int>(id)); };

    add(editCard_ = new ui::CustomCard(0, 0, 100, 100, "Nuovo utente"));
    editCard_->add(username_ = new ui::CustomInput(0, 0, 10, 30, "Nome utente", {}));
    editCard_->add(name_ = new ui::CustomInput(0, 0, 10, 30, "Nome e cognome", {}));
    editCard_->add(role_ = new ui::CustomChoice(0, 0, 10, 30, [](int) {}));
    std::vector<std::pair<int, std::string>> roles;
    for (int i = 0; i < kRoleCount; ++i) roles.push_back({i, std::string(toString(static_cast<Role>(i)))});
    role_->setItems(std::move(roles));
    editCard_->add(active_ = new ui::CustomChoice(0, 0, 10, 30, [](int) {}));
    active_->setItems({{1, "Attivo"}, {0, "Disattivato"}});
    editCard_->add(password_ = new ui::CustomInput(0, 0, 10, 30, "Password iniziale", {}));
    password_->type(FL_SECRET_INPUT);
    editCard_->add(save_ = new ui::CustomButton(0, 0, 10, 32, "Salva", [this] { save(); }, ui::CustomButton::Kind::Primary));
    editCard_->add(new_ = new ui::CustomButton(0, 0, 10, 32, "Nuovo utente", [this] { edit(0); }));
    editCard_->add(help_ = new ui::Label("Operatore macchina: consulta e riconosce gli allarmi.\nManutentore: anche modalità, variabili PLC, soglie, backup.\nAmministratore: anche macchine, stabilimento e utenti."));

    add(passwordCard_ = new ui::CustomCard(0, 0, 100, 100, "La mia password"));
    const auto secret = [this](const char* placeholder) {
        auto* i = new ui::CustomInput(0, 0, 10, 30, placeholder, {});
        i->type(FL_SECRET_INPUT);
        passwordCard_->add(i);
        return i;
    };
    current_ = secret("Password attuale");
    next_ = secret("Nuova password (almeno 8 caratteri)");
    repeat_ = secret("Ripetere la nuova password");
    passwordCard_->add(change_ = new ui::CustomButton(0, 0, 10, 32, "Cambia password", [this] { changePassword(); }));
    passwordCard_->add(offline_ = new ui::Label("Accesso con la chiave locale: utenti e password si modificano con il server collegato."));
}

void UsersPage::onShow() {
    const bool admin = ctx_.users && ctx_.user.can(Permission::ManageUsers);
    for (Fl_Widget* o : {static_cast<Fl_Widget*>(listCard_), static_cast<Fl_Widget*>(editCard_)}) admin ? o->show() : o->hide();
    for (Fl_Widget* o : std::initializer_list<Fl_Widget*>{current_, next_, repeat_, change_}) ctx_.users ? o->show() : o->hide();
    ctx_.users ? offline_->hide() : offline_->show();
    for (auto* i : {current_, next_, repeat_}) i->value("");
    relayout();
    if (!admin) return;
    edit(0);
    refresh();
}

void UsersPage::refresh() {
    ctx_.users->requestUsers([this](std::vector<User> users, const std::string& error) {
        if (!error.empty()) { ctx_.notify("Elenco utenti non disponibile: " + error, true); return; }
        users_ = std::move(users);
        const auto& t = Theme::get();
        std::vector<ui::TableRow> rows;
        for (const auto& u : users_)
            rows.push_back({u.id, {{u.name}, {u.username}, {std::string(toString(u.role))}, {u.active ? "Attivo" : "Disattivato", u.active ? t.good : t.neutral, true},
                                   {u.lastLogin ? timeutil::format(u.lastLogin) : "-"}}});
        table_->setRows(std::move(rows));
    });
}

void UsersPage::edit(int id) {
    const auto it = std::find_if(users_.begin(), users_.end(), [id](const auto& u) { return u.id == id; });
    const User u = it == users_.end() ? User{} : *it;
    editing_ = u.id;
    table_->setSelected(u.id);
    editCard_->setTitle(u.id ? "Modifica " + u.name : "Nuovo utente");
    username_->value(u.username.c_str());
    name_->value(u.name.c_str());
    role_->select(static_cast<int>(u.role));
    active_->select(u.active ? 1 : 0);
    password_->value("");
    password_->setPlaceholder(u.id ? "Nuova password (vuota: invariata)" : "Password iniziale (almeno 8 caratteri)");
}

void UsersPage::save() {
    User u;
    u.id = editing_;
    u.username = username_->value();
    u.name = name_->value();
    u.role = static_cast<Role>(role_->selected());
    u.active = active_->selected() == 1;
    ctx_.users->saveUser(u, password_->value(), [this, u](const std::string& error) {
        if (!error.empty()) { ctx_.notify("Utente non salvato: " + error, true); return; }
        ctx_.notify("Utente " + u.name + " salvato", false);
        if (u.id == ctx_.user.id && (!u.active || u.role != ctx_.user.role)) { ctx_.logout("I propri permessi sono cambiati: accedere di nuovo."); return; }
        edit(0);
        refresh();
    });
}

void UsersPage::changePassword() {
    if (std::string(next_->value()) != repeat_->value()) { ctx_.notify("Le due password nuove non coincidono", true); return; }
    ctx_.users->changePassword(current_->value(), next_->value(), [this](const std::string& error) {
        ctx_.notify(error.empty() ? "Password cambiata" : "Password non cambiata: " + error, !error.empty());
        if (error.empty()) for (auto* i : {current_, next_, repeat_}) i->value("");
    });
}

int UsersPage::layoutContent(int x, int y, int w, int) {
    const int width = std::min(w, 1100);
    if (listCard_->visible()) {
        y = row(x, y, width, 340, {{listCard_, 1.9}, {editCard_, 1}});
        table_->resize(listCard_->contentX(), listCard_->contentY(), listCard_->contentW(), listCard_->contentH());
        const int left = editCard_->contentX(), inner = editCard_->contentW();
        int cy = editCard_->contentY();
        for (Fl_Widget* o : std::initializer_list<Fl_Widget*>{username_, name_, role_, active_, password_}) { o->resize(left, cy, inner, 30); cy += 37; }
        save_->resize(left, cy + 2, 100, 32);
        new_->resize(left + 108, cy + 2, 120, 32);
        help_->resize(left, cy + 42, inner, 54);
    }
    y = row(x, y, width, 100, {{passwordCard_, 1}});
    const int left = passwordCard_->contentX(), cy = passwordCard_->contentY(), gap = 8, field = (passwordCard_->contentW() - 140 - 3 * gap) / 3;
    int cx = left;
    for (auto* i : {current_, next_, repeat_}) { i->resize(cx, cy, field, 30); cx += field + gap; }
    change_->resize(cx, cy - 1, 140, 32);
    offline_->resize(left, cy, passwordCard_->contentW(), 22);
    return y;
}

}  // namespace im::dashboard
