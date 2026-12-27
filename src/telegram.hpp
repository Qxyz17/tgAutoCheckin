#pragma once
#include "mtproto.hpp"
#include <string>
#include <vector>

namespace tgc {

struct Peer {
    int64_t id = 0;
    int64_t access_hash = 0;
    int kind = 0; // 0 用户 1 群 2 频道
    std::string username;
    std::string title;
};

struct SelfUser {
    int64_t id = 0;
    std::string username;
    std::string first_name;
};

// 包装 InvokeWithLayer(InitConnection(query))
Bytes makeInitWrapper(const Bytes& query);

Bytes makeExportLoginToken();
bool parseLoginToken(const Bytes& res, int64_t& expires, Bytes& token);
bool parseLoginTokenMigrate(const Bytes& res, int& dc, Bytes& token);
Bytes makeImportLoginToken(const Bytes& token);
bool parseLoginTokenSuccess(const Bytes& res, SelfUser& me);
bool parseLoginTokenSuccessAny(const Bytes& res, SelfUser& me);
bool parseAuthorization(const Bytes& res, SelfUser& me);

bool parseConfigurationDcs(const Bytes& res, std::vector<DcOption>& dcs);

Bytes makeGetState();
Bytes makeGetConfig();
Bytes makePingDelay(int64_t pingId, int32_t disconnectDelay);
Bytes makePing(int64_t pingId);
Bytes makeResolveUsername(const std::string& username);
bool parseResolvedPeer(const Bytes& res, Peer& out);
Bytes makeSendMessage(int64_t peerId, int64_t accessHash, int kind, const std::string& text, int64_t randomId);
Bytes makeGetSelf();
bool parseUsersFirst(const Bytes& res, SelfUser& me);
bool parseRpcUpdates(const Bytes& res, int32_t& pts);
bool isAuthorizedResult(const Bytes& res);

// 2FA
struct PasswordInfo {
    bool hasPassword = false;
    Bytes salt1, salt2, srpB;
    int64_t srpId = 0;
    int32_t g = 0;
    Bytes p;
    std::string hint;
};
bool parseAccountPassword(const Bytes& res, PasswordInfo& out);
Bytes makeCheckPassword(const PasswordInfo& info, const std::string& password);
Bytes makeGetPassword();

struct QrLogin {
    int64_t expires = 0;
    Bytes token;
    std::string url;
};

std::string peer_display(const Peer& p);
std::string make_username_from(const std::string& input);

} // namespace tgc
