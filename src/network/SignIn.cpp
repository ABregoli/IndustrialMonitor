#include "network/SignIn.h"

#include "core/Time.h"

namespace im {

SignInResult SignIn::local(const std::string& username, const std::string& password, SignInResult::Status success, const std::string& prefix) {
    SignInResult r;
    const auto login = store_.login(username, password, config_.network.offlineDays * timeutil::kDay);
    switch (login.status) {
        case LoginStatus::Ok:
            r.status = success;
            r.user = login.user;
            r.message = prefix;
            break;
        case LoginStatus::Invalid: r.message = prefix + "Nome utente o password non corretti"; break;
        case LoginStatus::Locked: r.message = prefix + "Troppi tentativi: riprovare fra " + std::to_string(login.retrySec) + " secondi"; break;
        case LoginStatus::Expired: r.message = prefix + "La chiave locale è scaduta: serve un accesso con il server collegato"; break;
    }
    return r;
}

SignInResult SignIn::attempt(const std::string& username, const std::string& password) {
    using Status = SignInResult::Status;
    if (!config_.network.client) return local(username, password, Status::Local, "");

    auto remote = remoteLogin(address(), store_.setting(trustKey(address())), username, password, config_);
    SignInResult r;
    r.fingerprint = remote.fingerprint;
    r.message = remote.message;
    switch (remote.status) {
        case RemoteLogin::Status::Ok:
            store_.cache(remote.session.user, password);
            r.status = Status::Server;
            r.user = remote.session.user;
            r.session = std::move(remote.session);
            return r;
        case RemoteLogin::Status::Rejected:
            store_.rejectedByServer(username, password);
            return r;
        case RemoteLogin::Status::UnknownServer:
            r.status = Status::TrustRequired;
            return r;
        case RemoteLogin::Status::ServerChanged:
        case RemoteLogin::Status::Refused: return r;
        case RemoteLogin::Status::Unreachable: break;
    }
    if (store_.empty()) {
        r.status = Status::CreateUser;
        return r;
    }
    return local(username, password, Status::Offline, "Server non raggiungibile. ");
}

}  // namespace im
