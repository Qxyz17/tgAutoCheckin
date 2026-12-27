#pragma once
#include "util.hpp"
#include <string>
#include <vector>
#include <stdexcept>

namespace tgc {

struct RpcError : std::runtime_error {
    int code;
    std::string text;
    RpcError(int c, const std::string& t) : std::runtime_error(t), code(c), text(t) {}
};
struct TransportError : std::runtime_error {
    explicit TransportError(const std::string& t) : std::runtime_error(t) {}
};

struct DcOption { int id = 0; std::string ip; int port = 443; };

struct AuthState {
    Bytes auth_key;
    int dc_id = 2;
    std::string host = "149.154.167.51";
    int port = 443;
    std::vector<DcOption> dc_options;
    std::string username;
};

std::vector<DcOption> parse_config_dcs(const Bytes& res);

class MtProto {
public:
    MtProto();
    ~MtProto();
    MtProto(const MtProto&) = delete;
    MtProto& operator=(const MtProto&) = delete;

    AuthState& auth() { return auth_; }
    const AuthState& auth() const { return auth_; }
    void setAuth(const AuthState& st);
    bool hasAuthKey() const { return auth_.auth_key.size() == 256; }

    void connect();
    void close();
    void invalidateAuth();
    void switchDc(int dc_id);

    Bytes invoke(const Bytes& query);

    static constexpr int32_t kLayer = 233;
    static constexpr int32_t kApiId = 2040;
    static constexpr const char* kApiHash = "b18441a1ff607e10a989891a5462e627";

private:
    void transportConnect();
    void sendFrame(const Bytes& payload);
    Bytes recvFrame();
    Bytes plainRequest(const Bytes& body);
    void handshake();
    Bytes sendAndWait(const Bytes& body);
    Bytes initWrapper(const Bytes& query);
    uint64_t nextMsgId();
    uint64_t sendEncrypted(const Bytes& body, bool contentRelated);
    void sendAcks(const std::vector<int64_t>& ids);
    void dispatchBody(int64_t msgId, const Bytes& body, uint64_t myId, bool& got, Bytes& result, bool& retry, std::vector<int64_t>& toAck);
    void dispatchFrame(const Bytes& frame, uint64_t myId, bool& got, Bytes& result, bool& retry, std::vector<int64_t>& toAck);
    void applyConfig(const Bytes& res);

    uintptr_t sock_ = ~(uintptr_t)0;
    int32_t send_seq_ = 0;
    AuthState auth_;
    bool initialized_ = false;
    uint64_t session_id_ = 0;
    int64_t salt_ = 0;
    int32_t seq_ = 0;
    uint64_t last_msg_id_ = 0;
    int64_t time_offset_ = 0;
};

} // namespace tgc
