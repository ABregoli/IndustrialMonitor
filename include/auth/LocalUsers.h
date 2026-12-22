#pragma once
#include "auth/UserStore.h"

namespace im {

// Gestione utenti della postazione autonoma. Le operazioni sono brevi e
// vengono eseguite subito, nel thread GUI.
class LocalUsers : public UserService {
public:
    LocalUsers(UserStore& store, std::function<void(const std::vector<User>&)> changed) : store_(store), changed_(std::move(changed)) {}
    void setCurrent(int userId) { current_ = userId; }

    void requestUsers(ListCallback done) override { done(store_.users(), ""); }
    void saveUser(const User& user, const std::string& password, DoneCallback done) override {
        done(attempt([&] { store_.save(user, password); changed_(store_.users()); }));
    }
    void changePassword(const std::string& current, const std::string& next, DoneCallback done) override {
        done(attempt([&] { store_.changePassword(current_, current, next); }));
    }

private:
    template <typename Fn>
    static std::string attempt(Fn&& fn) {
        try {
            fn();
            return {};
        } catch (const std::exception& e) {
            return e.what();
        }
    }
    UserStore& store_;
    std::function<void(const std::vector<User>&)> changed_;
    int current_ = 0;
};

}  // namespace im
