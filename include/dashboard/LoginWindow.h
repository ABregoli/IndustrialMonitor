#pragma once
#include <FL/Fl_Double_Window.H>

#include <string>

#include "network/SignIn.h"
#include "ui/Widgets.h"

namespace im::dashboard {

// Accesso al programma e creazione del primo utente.
class LoginWindow : public Fl_Double_Window {
public:
    LoginWindow(SignIn& signIn, UserStore& store, bool client, const std::string& message);
    // Falso se l'utente chiude la finestra senza accedere.
    bool run(SignInResult& result);
    void showCreate(const std::string& reason);
    int handle(int event) override;

private:
    class Heading;
    void showLogin(const std::string& message, bool error);
    void arrange();
    void submit();
    void login();
    void create();

    SignIn& signIn_;
    UserStore& store_;
    const bool client_;
    bool creating_ = false, busy_ = false, done_ = false;
    Heading* heading_;
    ui::CustomInput *username_, *name_, *password_, *repeat_;
    ui::CustomButton *confirm_, *cancel_;
    SignInResult result_;
};

}  // namespace im::dashboard
