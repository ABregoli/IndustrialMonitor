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

// Dashboard conservata su questo PC e, se c'e' il server, anche sul server: li' vale quella
// del server e la copia locale serve quando non risponde.
class LocalDashboards : public DashboardStore {
public:
    LocalDashboards(UserStore& store, std::string username, DashboardStore* server, std::string savedMessage)
        : store_(store), username_(std::move(username)), server_(server), savedMessage_(std::move(savedMessage)) {}
    std::string savedMessage() const override { return savedMessage_; }

    void requestDashboard(std::function<void(std::string, const std::string&)> done) override {
        if (!server_) { done(store_.dashboard(username_), ""); return; }
        server_->requestDashboard([this, done = std::move(done)](std::string layout, const std::string& error) {
            if (error.empty()) keep(layout); else layout = store_.dashboard(username_);
            done(std::move(layout), error);
        });
    }
    void saveDashboard(const std::string& layout, DoneCallback done) override {
        if (!server_) { done(keep(layout)); return; }
        server_->saveDashboard(layout, [this, layout, done = std::move(done)](const std::string& error) {
            if (error.empty()) keep(layout);
            done(error);
        });
    }

private:
    std::string keep(const std::string& layout) {
        try {
            store_.setDashboard(username_, layout);
            return {};
        } catch (const std::exception& e) {
            return e.what();
        }
    }
    UserStore& store_;
    std::string username_;
    DashboardStore* server_;
    std::string savedMessage_;
};

}  // namespace im
