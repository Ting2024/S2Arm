import Foundation

/// Play：交 launch 作业（作业层校验运行文件、恢复存档、拼宿主环境、起 s2arm-host 并等它退出）。
/// 界面不碰可执行路径和环境变量；支持同时运行多款不同游戏或同款不同用户，同款同用户互斥（按 taskId 各自跟踪与停止）。
public final class PlayService {
    private struct Entry {
        let gameId: String
        let playerKey: String
        let handle: JobHandle
    }

    private let client: JobClient
    private let lock = NSLock()
    private var entries: [String: Entry] = [:]

    public init(client: JobClient) {
        self.client = client
    }

    public var current: JobHandle? {
        lock.withLock { entries.values.first?.handle }
    }

    public var active: [JobHandle] {
        lock.withLock { entries.values.map(\.handle) }
    }

    public var isRunning: Bool {
        lock.withLock { !entries.isEmpty }
    }

    /// 起一局。uiLanguage：宿主内提示的语言（作业层只认 zh-Hans / en）。arguments：起局请求的附加字段（缺省没有：游戏语言跟系统、主机模式由作业层定）。
    /// 同一游戏且同一用户已有一局在跑时拒绝；不同游戏或同款不同用户允许同时运行。
    @discardableResult
    public func play(gameId: String, uiLanguage: String? = nil, arguments: [String: Any]? = nil,
                     onEvent: @escaping (JobEvent) -> Void = { _ in },
                     onFinish: @escaping (JobOutcome) -> Void = { _ in }) throws -> JobHandle {
        var extra = arguments ?? [:]
        extra["gameId"] = gameId
        if let uiLanguage, !uiLanguage.isEmpty { extra["uiLanguage"] = uiLanguage }   // 照原样带，作业层认（build.py 六门之外不设宿主界面语言）
        let rawPlayer = (extra["player"] as? [String: Any])?["user"] as? String
            ?? extra["playerUser"] as? String
        let playerKey = (rawPlayer?.isEmpty == false) ? rawPlayer! : "first"
        try lock.withLock {
            if entries.values.contains(where: { $0.gameId.lowercased() == gameId.lowercased() && $0.playerKey == playerKey }) {
                throw JobClientError("同一游戏和用户已有一局在运行，请先停止。")
            }
        }
        var finishedEarly: String?
        let handle = try client.start(operation: "launch", extra: extra, onEvent: onEvent, onFinish: { [weak self] outcome in
            self?.lock.withLock {
                if self?.entries.removeValue(forKey: outcome.taskId) == nil {
                    finishedEarly = outcome.taskId
                }
            }
            onFinish(outcome)
        })
        lock.withLock {
            if finishedEarly != handle.id {
                entries[handle.id] = Entry(gameId: gameId, playerKey: playerKey, handle: handle)
            }
        }
        return handle
    }

    /// 停指定这一局（未指定时停当前追踪到的一局）：请作业停（作业层停宿主、记取消）；结局照常从 onFinish 回来。
    public func stop(taskId: String? = nil) {
        let targets: [JobHandle] = lock.withLock {
            if let taskId {
                return entries[taskId].map { [$0.handle] } ?? []
            }
            return entries.values.first.map { [$0.handle] } ?? []
        }
        targets.forEach { $0.cancel() }
    }

    /// 停全部正在运行的游戏实例（退出更新或全停时用）。
    public func stopAll() {
        let targets = lock.withLock { entries.values.map(\.handle) }
        targets.forEach { $0.cancel() }
    }
}
