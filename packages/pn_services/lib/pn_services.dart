/// PISEN Next 外部服务。业务只认 [ServiceHub] 和 api.dart 里的接口；
/// 填写、授权、测试、导入用 [DefaultServiceHub]。怎么用见 docs/交接/pn_services.md。
library;

export 'src/api.dart';
export 'src/chat.dart' show ChatDepth, ChatVendor;
export 'src/dingtalk.dart' show DingPart;
export 'src/hub.dart' show DefaultServiceHub, ImportOutcome;
export 'src/net.dart' show LogSink, redact, serviceName;
export 'src/oauth.dart' show OpenAuthPage;
export 'src/provision.dart' show provisionSchema, serviceFields;
// 比价中转的约定，手机和 cloud 共用一份编解码。
export 'src/relay.dart'
    show
        RelayError,
        RelayPlatform,
        RelayQuery,
        RelayStatus,
        offerToJson,
        relayHealthPath,
        relayKeyHeader,
        relaySearchPath;
