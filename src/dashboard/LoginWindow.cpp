#include "dashboard/LoginWindow.h"

#include <windows.h>

#include <FL/Fl.H>
#include <FL/fl_ask.H>
#include <FL/fl_draw.H>

#include <chrono>
#include <future>

namespace im::dashboard {
using ui::Theme;
namespace {
constexpr int kWidth = 440, kMargin = 36, kMessageTop = 104, kFieldsTop = 176;
}

class LoginWindow::Heading : public Fl_Widget {
public:
    Heading() : Fl_Widget(0, 0, kWidth, kFieldsTop) {}
    void setTitle(std::string s) { title_ = std::move(s); redraw(); }
    void setMessage(std::string s, bool error) { message_ = std::move(s); error_ = error; redraw(); }

protected:
    void draw() override {
        const auto& t = Theme::get();
        fl_color(t.background);
        fl_rectf(x(), y(), w(), h());
        fl_color(t.accent);
        fl_rounded_rectf(kMargin, 28, 32, 32, 7);
        ui::drawIcon(ui::Icon::Gauge, kMargin + 16, 44, t.accentText);
        ui::draw::text("Industrial Monitor", kMargin + 44, 50, t.textPrimary, t.sizeTitle + 2, true);
        ui::draw::textIn(title_, kMargin, 76, w() - 2 * kMargin, 22, t.textPrimary, t.sizeNormal + 1, FL_ALIGN_LEFT, true);
        fl_font(Theme::regular, t.sizeNormal);
        fl_color(error_ ? t.critical : t.textSecondary);
        fl_draw(message_.c_str(), kMargin, kMessageTop, w() - 2 * kMargin, kFieldsTop - kMessageTop - 8, static_cast<Fl_Align>(FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_WRAP), nullptr, 0);
    }

private:
    std::string title_, message_;
    bool error_ = false;
};

LoginWindow::LoginWindow(SignIn& signIn, UserStore& store, bool client, const std::string& message)
    : Fl_Double_Window(kWidth, 400, "Industrial Monitor - Accesso"), signIn_(signIn), store_(store), client_(client) {
    color(Theme::get().background);
    heading_ = new Heading;
    const auto field = [this](const char* placeholder, bool secret) {
        auto* i = new ui::CustomInput(kMargin, 0, kWidth - 2 * kMargin, 34, placeholder, [this] { submit(); });
        if (secret) i->type(FL_SECRET_INPUT);
        return i;
    };
    username_ = field("Nome utente", false);
    name_ = field("Nome e cognome", false);
    password_ = field("Password", true);
    repeat_ = field("Ripetere la password", true);
    confirm_ = new ui::CustomButton(kMargin, 0, 180, 36, "", [this] { submit(); }, ui::CustomButton::Kind::Primary);
    cancel_ = new ui::CustomButton(kWidth - kMargin - 176, 0, 176, 36, "", [this] {
        if (busy_) return;
        if (creating_ && client_) showLogin("", false); else hide();
    });
    end();
    icon(LoadIconW(GetModuleHandleW(nullptr), L"IDI_APP"));
    if (!client_ && store_.empty()) showCreate("Primo avvio: creare l'amministratore di questa postazione. Gli altri utenti si aggiungono dalla pagina Utenti.");
    else showLogin(message, !message.empty());
}

void LoginWindow::showLogin(const std::string& message, bool error) {
    creating_ = false;
    heading_->setTitle(client_ ? "Accesso al server " + signIn_.address().label() : "Accesso");
    heading_->setMessage(message.empty() ? "Inserire nome utente e password." : message, error);
    confirm_->setText("Accedi");
    cancel_->setText("Chiudi");
    arrange();
}

void LoginWindow::showCreate(const std::string& reason) {
    creating_ = true;
    heading_->setTitle("Nuovo amministratore");
    heading_->setMessage(reason, false);
    confirm_->setText("Crea e accedi");
    cancel_->setText(client_ ? "Indietro" : "Chiudi");
    arrange();
}

void LoginWindow::arrange() {
    int y = kFieldsTop;
    for (auto* i : {username_, name_, password_, repeat_}) {
        const bool used = creating_ || i == username_ || i == password_;
        used ? i->show() : i->hide();
        if (!used) continue;
        i->resize(kMargin, y, i->w(), i->h());
        y += 44;
    }
    confirm_->position(kMargin, y + 10);
    cancel_->position(kWidth - kMargin - cancel_->w(), y + 10);
    size(kWidth, y + 10 + 36 + 30);
    (username_->size() ? password_ : username_)->take_focus();
    redraw();
}

int LoginWindow::handle(int event) {
    if (event == FL_SHORTCUT && Fl::event_key() == FL_Escape) return 1;
    return Fl_Double_Window::handle(event);
}

bool LoginWindow::run(SignInResult& result) {
    position(Fl::x() + (Fl::w() - w()) / 2, Fl::y() + (Fl::h() - h()) / 3);
    show();
    while (shown() || busy_) Fl::wait(1.0);
    if (done_) result = std::move(result_);
    return done_;
}

void LoginWindow::submit() {
    if (busy_) return;
    creating_ ? create() : login();
}

void LoginWindow::login() {
    const std::string username = username_->value(), password = password_->value();
    if (username.empty() || password.empty()) { showLogin("Inserire nome utente e password.", true); return; }
    busy_ = true;
    heading_->setMessage(client_ ? "Collegamento al server in corso..." : "Verifica in corso...", false);
    const auto attempt = [&] {
        auto future = std::async(std::launch::async, [&] { return signIn_.attempt(username, password); });
        while (future.wait_for(std::chrono::seconds(0)) != std::future_status::ready) Fl::wait(0.05);
        return future.get();
    };
    SignInResult r;
    try {
        r = attempt();
        if (r.status == SignInResult::Status::TrustRequired &&
            fl_choice("Primo collegamento al server %s.\n\nConfrontare questa impronta con quella mostrata sul server:\n\n%s\n\nProseguire solo se coincidono.", "Annulla", "Coincidono", nullptr,
                      signIn_.address().label().c_str(), r.fingerprint.c_str()) == 1) {
            signIn_.trust(r.fingerprint);
            r = attempt();
        }
    } catch (const std::exception& e) {
        r = {};
        r.message = e.what();
    }
    busy_ = false;
    password_->value("");
    using Status = SignInResult::Status;
    switch (r.status) {
        case Status::Local:
        case Status::Server:
        case Status::Offline:
            result_ = std::move(r);
            done_ = true;
            hide();
            return;
        case Status::CreateUser:
            showCreate("Server non raggiungibile e nessuna chiave su questo PC. Si può creare un amministratore locale per lavorare senza server.");
            return;
        case Status::TrustRequired: showLogin("Server non confermato.", true); return;
        case Status::Failed: showLogin(r.message, true); return;
    }
}

void LoginWindow::create() {
    try {
        const std::string password = password_->value();
        if (password != repeat_->value()) throw std::invalid_argument("Le password non coincidono");
        User u;
        u.username = username_->value();
        u.name = name_->value();
        u.role = Role::Administrator;
        result_.user = store_.save(u, password);
        result_.status = client_ ? SignInResult::Status::Offline : SignInResult::Status::Local;
        done_ = true;
        hide();
    } catch (const std::exception& e) {
        heading_->setMessage(e.what(), true);
    }
}

}  // namespace im::dashboard
