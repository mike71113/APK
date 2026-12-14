#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr char kLogTag[] = "GlassboundXR";
constexpr float kPi = 3.14159265358979323846f;

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, kLogTag, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, kLogTag, __VA_ARGS__)

bool XrOk(XrResult result, const char* operation) {
    if (XR_FAILED(result)) {
        LOGE("%s failed: %d", operation, result);
        return false;
    }
    return true;
}

struct Vec3 {
    float x = 0;
    float y = 0;
    float z = 0;
};

struct Color {
    float r;
    float g;
    float b;
};

struct Vertex {
    float x;
    float y;
    float z;
    float r;
    float g;
    float b;
};

struct Enemy {
    Vec3 position;
    float angle = 0;
    bool shattered = false;
};

struct Shard {
    Vec3 position;
    Vec3 velocity;
    float life = 1.0f;
};

struct Item {
    Vec3 position;
    bool held = false;
};

struct Matrix {
    float m[16]{};
};

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Scale(Vec3 a, float amount) { return {a.x * amount, a.y * amount, a.z * amount}; }

float LengthXZ(Vec3 value) {
    return std::sqrt(value.x * value.x + value.z * value.z);
}

Vec3 RotateByQuaternion(XrQuaternionf q, Vec3 v) {
    const Vec3 u{q.x, q.y, q.z};
    const float dotUV = u.x * v.x + u.y * v.y + u.z * v.z;
    const float dotUU = u.x * u.x + u.y * u.y + u.z * u.z;
    const Vec3 cross{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    return Add(Add(Scale(u, 2.0f * dotUV), Scale(v, q.w * q.w - dotUU)),
               Scale(cross, 2.0f * q.w));
}

Matrix Multiply(const Matrix& a, const Matrix& b) {
    Matrix result;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            for (int k = 0; k < 4; ++k) {
                result.m[column * 4 + row] += a.m[k * 4 + row] * b.m[column * 4 + k];
            }
        }
    }
    return result;
}

Matrix Projection(const XrFovf& fov) {
    const float left = std::tan(fov.angleLeft);
    const float right = std::tan(fov.angleRight);
    const float down = std::tan(fov.angleDown);
    const float up = std::tan(fov.angleUp);
    constexpr float nearPlane = 0.05f;
    constexpr float farPlane = 80.0f;
    Matrix result;
    result.m[0] = 2.0f / (right - left);
    result.m[5] = 2.0f / (up - down);
    result.m[8] = (right + left) / (right - left);
    result.m[9] = (up + down) / (up - down);
    result.m[10] = -(farPlane + nearPlane) / (farPlane - nearPlane);
    result.m[11] = -1.0f;
    result.m[14] = -(2.0f * farPlane * nearPlane) / (farPlane - nearPlane);
    return result;
}

Matrix ViewMatrix(const XrPosef& pose, Vec3 playerPosition) {
    const float x = pose.orientation.x;
    const float y = pose.orientation.y;
    const float z = pose.orientation.z;
    const float w = pose.orientation.w;
    const float cameraX = playerPosition.x + pose.position.x;
    const float cameraY = playerPosition.y + pose.position.y;
    const float cameraZ = playerPosition.z + pose.position.z;
    Matrix result;
    result.m[0] = 1.0f - 2.0f * (y * y + z * z);
    result.m[1] = 2.0f * (x * y + z * w);
    result.m[2] = 2.0f * (x * z - y * w);
    result.m[4] = 2.0f * (x * y - z * w);
    result.m[5] = 1.0f - 2.0f * (x * x + z * z);
    result.m[6] = 2.0f * (y * z + x * w);
    result.m[8] = 2.0f * (x * z + y * w);
    result.m[9] = 2.0f * (y * z - x * w);
    result.m[10] = 1.0f - 2.0f * (x * x + y * y);
    result.m[15] = 1.0f;

    const float r00 = result.m[0], r01 = result.m[4], r02 = result.m[8];
    const float r10 = result.m[1], r11 = result.m[5], r12 = result.m[9];
    const float r20 = result.m[2], r21 = result.m[6], r22 = result.m[10];
    result.m[0] = r00; result.m[4] = r10; result.m[8] = r20;
    result.m[1] = r01; result.m[5] = r11; result.m[9] = r21;
    result.m[2] = r02; result.m[6] = r12; result.m[10] = r22;
    result.m[12] = -(result.m[0] * cameraX + result.m[4] * cameraY + result.m[8] * cameraZ);
    result.m[13] = -(result.m[1] * cameraX + result.m[5] * cameraY + result.m[9] * cameraZ);
    result.m[14] = -(result.m[2] * cameraX + result.m[6] * cameraY + result.m[10] * cameraZ);
    return result;
}

void AddLine(std::vector<Vertex>& vertices, Vec3 a, Vec3 b, Color color) {
    vertices.push_back({a.x, a.y, a.z, color.r, color.g, color.b});
    vertices.push_back({b.x, b.y, b.z, color.r, color.g, color.b});
}

void AddBox(std::vector<Vertex>& vertices, Vec3 center, Vec3 halfSize, Color color) {
    const std::array<Vec3, 8> corners{{
        {center.x - halfSize.x, center.y - halfSize.y, center.z - halfSize.z},
        {center.x + halfSize.x, center.y - halfSize.y, center.z - halfSize.z},
        {center.x + halfSize.x, center.y + halfSize.y, center.z - halfSize.z},
        {center.x - halfSize.x, center.y + halfSize.y, center.z - halfSize.z},
        {center.x - halfSize.x, center.y - halfSize.y, center.z + halfSize.z},
        {center.x + halfSize.x, center.y - halfSize.y, center.z + halfSize.z},
        {center.x + halfSize.x, center.y + halfSize.y, center.z + halfSize.z},
        {center.x - halfSize.x, center.y + halfSize.y, center.z + halfSize.z},
    }};
    constexpr int edges[][2] = {
        {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7},
    };
    for (const auto& edge : edges) AddLine(vertices, corners[edge[0]], corners[edge[1]], color);
}

class Game {
public:
    Game() { SpawnWave(); }

    void Update(float dt, float stickX, float stickY, Vec3 headForward, bool punch) {
        headForward.y = 0;
        const float facingLength = std::max(0.001f, LengthXZ(headForward));
        headForward = Scale(headForward, 1.0f / facingLength);
        const Vec3 right{headForward.z, 0, -headForward.x};
        const float moveSpeed = level_ == 1 ? 1.6f : 2.5f;
        player_.x += (right.x * stickX + headForward.x * stickY) * moveSpeed * dt;
        player_.z += (right.z * stickX + headForward.z * stickY) * moveSpeed * dt;
        player_.x = std::clamp(player_.x, -7.5f, 7.5f);
        player_.z = std::clamp(player_.z, -7.5f, 7.5f);

        for (Enemy& enemy : enemies_) {
            if (enemy.shattered) continue;
            Vec3 delta = Sub(player_, enemy.position);
            const float distance = LengthXZ(delta);
            if (distance > 0.9f && distance < 8.0f) {
                const float speed = level_ == 1 ? 0.45f : 0.8f;
                enemy.position.x += delta.x / distance * speed * dt;
                enemy.position.z += delta.z / distance * speed * dt;
                enemy.angle = std::atan2(delta.x, delta.z);
            }
            const float toward = delta.x * headForward.x + delta.z * headForward.z;
            const float reach = HasItem() ? 2.4f : 1.65f;
            if (punch && distance < reach && toward > 0) Shatter(enemy, delta);
        }

        for (Shard& shard : shards_) {
            shard.velocity.y -= 3.0f * dt;
            shard.position = Add(shard.position, Scale(shard.velocity, dt));
            shard.life -= dt;
        }
        shards_.erase(std::remove_if(shards_.begin(), shards_.end(),
                                     [](const Shard& shard) { return shard.life <= 0; }),
                      shards_.end());

        for (Item& item : items_) {
            const Vec3 delta = Sub(player_, item.position);
            if (!item.held && LengthXZ(delta) < 0.9f) item.held = true;
        }

        bool allDown = !enemies_.empty();
        for (const Enemy& enemy : enemies_) allDown &= enemy.shattered;
        if (allDown) {
            levelTimer_ += dt;
            if (levelTimer_ > 2.5f) {
                levelTimer_ = 0;
                level_ = (level_ + 1) % 3;
                ++wave_;
                SpawnWave();
            }
        }
    }

    void BuildScene(std::vector<Vertex>& vertices, Vec3 headPosition, Vec3 headForward) const {
        const Color world{0.93f, 0.93f, 0.93f};
        const Color white{0.985f, 0.985f, 0.985f};
        const Color black{0.015f, 0.015f, 0.015f};
        const Color red{0.88f, 0.025f, 0.025f};

        AddBox(vertices, {0, -0.15f, 0}, {8.5f, 0.02f, 8.5f}, world);
        AddBox(vertices, {0, 3.7f, 0}, {8.5f, 0.02f, 8.5f}, white);
        AddBox(vertices, {-8.45f, 1.75f, 0}, {0.02f, 1.95f, 8.5f}, world);
        AddBox(vertices, {8.45f, 1.75f, 0}, {0.02f, 1.95f, 8.5f}, world);
        AddBox(vertices, {0, 1.75f, -8.45f}, {8.5f, 1.95f, 0.02f}, world);
        AddBox(vertices, {0, 1.75f, 8.45f}, {8.5f, 1.95f, 0.02f}, world);

        for (int i = -7; i <= 7; i += 2) {
            AddLine(vertices, {-7.8f, -0.125f, static_cast<float>(i)},
                    {7.8f, -0.125f, static_cast<float>(i)}, white);
            AddLine(vertices, {static_cast<float>(i), -0.125f, -7.8f},
                    {static_cast<float>(i), -0.125f, 7.8f}, white);
        }
        AddLevelFeatures(vertices, white, world);

        for (const Enemy& enemy : enemies_) {
            if (!enemy.shattered) AddStick(vertices, enemy.position, enemy.angle, red, true);
        }
        for (const Shard& shard : shards_) {
            AddLine(vertices, shard.position, Add(shard.position, Scale(shard.velocity, 0.08f)), red);
        }
        for (const Item& item : items_) {
            if (!item.held) {
                AddBox(vertices, item.position, {0.12f, 0.12f, 0.35f}, black);
            }
        }
        if (HasItem()) {
            Vec3 forward{headForward.x, 0, headForward.z};
            const float length = std::max(0.001f, LengthXZ(forward));
            forward = Scale(forward, 1.0f / length);
            const Vec3 right{forward.z, 0, -forward.x};
            const Vec3 hand = Add(Add(headPosition, Scale(forward, 0.45f)),
                                  Add(Scale(right, 0.18f), {0, -0.3f, 0}));
            const Vec3 weapon = Add(hand, Scale(forward, 0.65f));
            AddLine(vertices, hand, weapon, black);
            AddLine(vertices, Sub(hand, Scale(right, 0.08f)), Add(hand, Scale(right, 0.08f)), black);
        } else {
            Vec3 forward{headForward.x, 0, headForward.z};
            forward = Scale(forward, 1.0f / std::max(0.001f, LengthXZ(forward)));
            const Vec3 right{forward.z, 0, -forward.x};
            for (float side : {-1.0f, 1.0f}) {
                const Vec3 shoulder = Add(Add(headPosition, Scale(right, side * 0.22f)), {0, -0.3f, 0});
                const Vec3 fist = Add(Add(headPosition, Scale(right, side * 0.12f)),
                                      Add(Scale(forward, 0.42f), {0, -0.5f, 0}));
                AddLine(vertices, shoulder, fist, black);
            }
        }
    }

    Vec3 PlayerPosition() const { return player_; }
    int Level() const { return level_; }

private:
    void SpawnWave() {
        enemies_.clear();
        const std::array<Vec3, 4> points{{
            {-6.0f, 0, -5.0f}, {6.0f, 0, -4.0f}, {-5.0f, 0, 5.0f}, {5.0f, 0, 5.0f},
        }};
        const int count = std::min(4, 2 + wave_ / 2);
        for (int i = 0; i < count; ++i) enemies_.push_back({points[i], 0, false});
        items_ = {{{-2.2f, 0.14f, 1.8f}, false}, {{2.4f, 0.14f, -1.5f}, false}};
        shards_.clear();
    }

    bool HasItem() const {
        for (const Item& item : items_) if (item.held) return true;
        return false;
    }

    void Shatter(Enemy& enemy, Vec3 direction) {
        enemy.shattered = true;
        const float length = std::max(0.1f, LengthXZ(direction));
        std::uniform_real_distribution<float> angle(0, 2 * kPi);
        std::uniform_real_distribution<float> speed(0.6f, 2.6f);
        std::uniform_real_distribution<float> lift(0.5f, 3.0f);
        for (int i = 0; i < 12; ++i) {
            const float a = angle(random_);
            const float v = speed(random_);
            shards_.push_back({{enemy.position.x, 0.7f + lift(random_) * 0.15f, enemy.position.z},
                               {std::cos(a) * v + direction.x / length * 1.4f, lift(random_),
                                std::sin(a) * v + direction.z / length * 1.4f},
                               1.15f});
        }
    }

    static void AddStick(std::vector<Vertex>& vertices, Vec3 position, float angle, Color color, bool glass) {
        const float sinAngle = std::sin(angle), cosAngle = std::cos(angle);
        const float hip = 0.68f, shoulder = 1.15f;
        auto point = [position, sinAngle, cosAngle](float x, float y, float z) {
            return Vec3{position.x + x * cosAngle + z * sinAngle,
                        position.y + y,
                        position.z - x * sinAngle + z * cosAngle};
        };
        AddLine(vertices, point(0, 0.12f, 0), point(0, hip, 0), color);
        AddLine(vertices, point(0, hip, 0), point(0, shoulder, 0), color);
        AddLine(vertices, point(0, shoulder, 0), point(-0.15f, 0.88f, 0), color);
        AddLine(vertices, point(0, shoulder, 0), point(-0.38f, 0.86f, 0), color);
        AddLine(vertices, point(0, shoulder, 0), point(0.38f, 0.86f, 0), color);
        AddLine(vertices, point(0, hip, 0), point(-0.25f, 0.08f, 0), color);
        AddLine(vertices, point(0, hip, 0), point(0.25f, 0.08f, 0), color);
        const Vec3 head = point(0, 1.64f, 0);
        for (int i = 0; i < 8; ++i) {
            const float a = i * (2 * kPi / 8);
            const float b = (i + 1) * (2 * kPi / 8);
            AddLine(vertices, {head.x + std::cos(a) * 0.12f, head.y + std::sin(a) * 0.12f, head.z},
                    {head.x + std::cos(b) * 0.12f, head.y + std::sin(b) * 0.12f, head.z}, color);
        }
        if (glass) {
            const Color glint{1.0f, 0.38f, 0.38f};
            AddLine(vertices, point(0, 1.12f, 0.015f), point(0, 0.72f, 0.015f), glint);
        }
    }

    void AddLevelFeatures(std::vector<Vertex>& vertices, Color white, Color edge) const {
        if (level_ == 0) {
            for (int i = 0; i < 4; ++i) {
                AddBox(vertices, {-5.0f + i * 3.2f, 1.2f + (i % 2) * 0.45f, -3.2f},
                       {0.85f, 0.08f, 0.75f}, white);
            }
        } else if (level_ == 1) {
            for (int i = 0; i < 5; ++i) {
                AddBox(vertices, {-6.0f + i * 3.0f, 0.55f, -3.7f}, {0.55f, 0.06f, 0.55f}, white);
            }
            AddLine(vertices, {-8.0f, 1.55f, -7.3f}, {8.0f, 1.55f, -7.3f}, edge);
        } else {
            AddBox(vertices, {0, 2.9f, -5.6f}, {5.0f, 0.22f, 0.22f}, edge);
            for (int i = 0; i < 4; ++i) {
                AddBox(vertices, {-5.5f + i * 3.6f, 1.5f, -4.4f}, {0.15f, 1.5f, 0.15f}, edge);
            }
        }
    }

    Vec3 player_{};
    std::vector<Enemy> enemies_;
    std::vector<Shard> shards_;
    std::vector<Item> items_;
    std::mt19937 random_{std::random_device{}()};
    float levelTimer_ = 0;
    int level_ = 0;
    int wave_ = 0;
};

class QuestApp {
public:
    explicit QuestApp(android_app* app) : app_(app) {}

    bool Initialize() {
        if (!InitializeLoader() || !CreateInstance() || !CreateSystem() ||
            !CreateGraphics() || !CreateSession() || !CreateActions() ||
            !CreateSwapchains()) return false;
        LOGI("OpenXR session initialized");
        return true;
    }

    void Run() {
        app_->userData = this;
        app_->onAppCmd = HandleCommand;
        if (!Initialize()) {
            ANativeActivity_finish(app_->activity);
            Shutdown();
            return;
        }

        while (app_->destroyRequested == 0 && !exitRequested_) {
            int events = 0;
            android_poll_source* source = nullptr;
            const int timeout = resumed_ ? 0 : -1;
            const int pollResult =
                ALooper_pollOnce(timeout, nullptr, &events, reinterpret_cast<void**>(&source));
            if (pollResult >= 0 && source) source->process(app_, source);
            if (app_->destroyRequested != 0) break;
            PollXrEvents();
            if (sessionRunning_ && resumed_) RenderFrame();
            else if (resumed_) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        Shutdown();
    }

private:
    struct Swapchain {
        XrSwapchain handle = XR_NULL_HANDLE;
        int32_t width = 0;
        int32_t height = 0;
        std::vector<XrSwapchainImageOpenGLESKHR> images;
        std::vector<GLuint> framebuffers;
        std::vector<GLuint> depthBuffers;
    };

    static void HandleCommand(android_app* app, int32_t command) {
        auto* self = static_cast<QuestApp*>(app->userData);
        if (!self) return;
        if (command == APP_CMD_RESUME) self->resumed_ = true;
        if (command == APP_CMD_PAUSE) self->resumed_ = false;
    }

    bool InitializeLoader() {
        PFN_xrVoidFunction function = nullptr;
        if (!XrOk(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", &function),
                  "xrGetInstanceProcAddr(xrInitializeLoaderKHR)")) return false;
        auto initializeLoader = reinterpret_cast<PFN_xrInitializeLoaderKHR>(function);
        if (!initializeLoader) return false;
        XrLoaderInitInfoAndroidKHR loaderInfo{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        loaderInfo.applicationVM = app_->activity->vm;
        loaderInfo.applicationContext = app_->activity->clazz;
        return XrOk(initializeLoader(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR*>(&loaderInfo)),
                    "xrInitializeLoaderKHR");
    }

    bool CreateInstance() {
        const char* extensions[] = {
            XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
            XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
        };
        XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO};
        std::strncpy(info.applicationInfo.applicationName, "Glassbound VR", XR_MAX_APPLICATION_NAME_SIZE - 1);
        info.applicationInfo.applicationVersion = 1;
        std::strncpy(info.applicationInfo.engineName, "Glassbound Native", XR_MAX_ENGINE_NAME_SIZE - 1);
        info.applicationInfo.engineVersion = 1;
        info.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
        info.enabledExtensionCount = 2;
        info.enabledExtensionNames = extensions;
        XrInstanceCreateInfoAndroidKHR androidInfo{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
        androidInfo.applicationVM = app_->activity->vm;
        androidInfo.applicationActivity = app_->activity->clazz;
        info.next = &androidInfo;
        return XrOk(xrCreateInstance(&info, &instance_), "xrCreateInstance");
    }

    bool CreateSystem() {
        XrSystemGetInfo info{XR_TYPE_SYSTEM_GET_INFO};
        info.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        return XrOk(xrGetSystem(instance_, &info, &system_), "xrGetSystem");
    }

    bool CreateGraphics() {
        PFN_xrGetOpenGLESGraphicsRequirementsKHR getRequirements = nullptr;
        if (!XrOk(xrGetInstanceProcAddr(instance_, "xrGetOpenGLESGraphicsRequirementsKHR",
                                        reinterpret_cast<PFN_xrVoidFunction*>(&getRequirements)),
                  "xrGetOpenGLESGraphicsRequirementsKHR lookup")) return false;
        XrGraphicsRequirementsOpenGLESKHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
        if (!XrOk(getRequirements(instance_, system_, &requirements), "xrGetOpenGLESGraphicsRequirementsKHR")) return false;

        display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr)) {
            LOGE("Could not initialize EGL display: 0x%x", eglGetError());
            return false;
        }
        if (!eglBindAPI(EGL_OPENGL_ES_API)) {
            LOGE("Could not bind OpenGL ES API: 0x%x", eglGetError());
            return false;
        }
        const EGLint configAttributes[] = {
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_NONE,
        };
        EGLint configCount = 0;
        if (!eglChooseConfig(display_, configAttributes, &config_, 1, &configCount) || configCount == 0) {
            LOGE("Could not choose EGL config: 0x%x", eglGetError());
            return false;
        }
        const EGLint surfaceAttributes[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
        surface_ = eglCreatePbufferSurface(display_, config_, surfaceAttributes);
        const EGLint contextAttributes[] = {
            EGL_CONTEXT_MAJOR_VERSION_KHR, 3,
            EGL_CONTEXT_MINOR_VERSION_KHR, 2,
            EGL_NONE,
        };
        context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, contextAttributes);
        if (surface_ == EGL_NO_SURFACE || context_ == EGL_NO_CONTEXT ||
            !eglMakeCurrent(display_, surface_, surface_, context_)) {
            LOGE("Could not create EGL context: 0x%x", eglGetError());
            return false;
        }
        const XrVersion desiredVersion = XR_MAKE_VERSION(3, 2, 0);
        if (requirements.minApiVersionSupported > desiredVersion) {
            LOGE("OpenXR runtime requires a newer OpenGL ES version");
            return false;
        }
        return CreateRenderer();
    }

    bool CreateRenderer() {
        static constexpr char vertexShader[] =
            "#version 300 es\n"
            "layout(location=0) in vec3 aPosition;\n"
            "layout(location=1) in vec3 aColor;\n"
            "uniform mat4 uMvp;\n"
            "out vec3 vColor;\n"
            "void main(){ gl_Position=uMvp*vec4(aPosition,1.0); vColor=aColor; }\n";
        static constexpr char fragmentShader[] =
            "#version 300 es\n"
            "precision mediump float;\n"
            "in vec3 vColor;\n"
            "out vec4 fragColor;\n"
            "void main(){ fragColor=vec4(vColor,1.0); }\n";
        const auto compile = [](GLenum type, const char* source) {
            GLuint shader = glCreateShader(type);
            glShaderSource(shader, 1, &source, nullptr);
            glCompileShader(shader);
            GLint status = GL_FALSE;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
            if (status != GL_TRUE) {
                char log[1024]{};
                glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
                LOGE("Shader compilation failed: %s", log);
                glDeleteShader(shader);
                return GLuint{0};
            }
            return shader;
        };
        const GLuint vs = compile(GL_VERTEX_SHADER, vertexShader);
        const GLuint fs = compile(GL_FRAGMENT_SHADER, fragmentShader);
        if (!vs || !fs) return false;
        program_ = glCreateProgram();
        glAttachShader(program_, vs);
        glAttachShader(program_, fs);
        glLinkProgram(program_);
        glDeleteShader(vs);
        glDeleteShader(fs);
        GLint linked = GL_FALSE;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE) {
            char log[1024]{};
            glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
            LOGE("Program linking failed: %s", log);
            return false;
        }
        mvpLocation_ = glGetUniformLocation(program_, "uMvp");
        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &vbo_);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, x)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, r)));
        return true;
    }

    bool CreateSession() {
        XrGraphicsBindingOpenGLESAndroidKHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
        binding.display = display_;
        binding.config = config_;
        binding.context = context_;
        XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
        sessionInfo.next = &binding;
        sessionInfo.systemId = system_;
        if (!XrOk(xrCreateSession(instance_, &sessionInfo, &session_), "xrCreateSession")) return false;

        XrReferenceSpaceCreateInfo spaceInfo{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
        spaceInfo.poseInReferenceSpace.orientation.w = 1.0f;
        if (!XrOk(xrCreateReferenceSpace(session_, &spaceInfo, &space_), "xrCreateReferenceSpace")) return false;

        uint32_t viewCount = 0;
        if (!XrOk(xrEnumerateViewConfigurationViews(instance_, system_,
                                                     XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                                     0, &viewCount, nullptr),
                  "xrEnumerateViewConfigurationViews(count)")) return false;
        if (viewCount != 2) {
            LOGE("Expected stereo views, got %u", viewCount);
            return false;
        }
        std::array<XrViewConfigurationView, 2> viewConfigs{{
            {XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW},
        }};
        if (!XrOk(xrEnumerateViewConfigurationViews(instance_, system_,
                                                     XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                                     viewCount, &viewCount, viewConfigs.data()),
                  "xrEnumerateViewConfigurationViews")) return false;
        const XrViewConfigurationView& viewConfig = viewConfigs[0];
        viewWidth_ = viewConfig.recommendedImageRectWidth;
        viewHeight_ = viewConfig.recommendedImageRectHeight;
        return true;
    }

    bool CreateActions() {
        XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
        std::strncpy(setInfo.actionSetName, "gameplay", XR_MAX_ACTION_SET_NAME_SIZE - 1);
        std::strncpy(setInfo.localizedActionSetName, "Gameplay", XR_MAX_LOCALIZED_ACTION_SET_NAME_SIZE - 1);
        setInfo.priority = 0;
        if (!XrOk(xrCreateActionSet(instance_, &setInfo, &actionSet_), "xrCreateActionSet")) return false;

        if (!XrOk(xrStringToPath(instance_, "/user/hand/left", &leftHand_), "left controller path") ||
            !XrOk(xrStringToPath(instance_, "/user/hand/right", &rightHand_), "right controller path")) return false;

        const XrPath hands[] = {leftHand_};
        XrActionCreateInfo moveInfo{XR_TYPE_ACTION_CREATE_INFO};
        moveInfo.actionType = XR_ACTION_TYPE_VECTOR2F_INPUT;
        std::strncpy(moveInfo.actionName, "move", XR_MAX_ACTION_NAME_SIZE - 1);
        std::strncpy(moveInfo.localizedActionName, "Move", XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
        moveInfo.countSubactionPaths = 1;
        moveInfo.subactionPaths = hands;
        if (!XrOk(xrCreateAction(actionSet_, &moveInfo, &moveAction_), "xrCreateAction(move)")) return false;

        const XrPath rightHand[] = {rightHand_};
        XrActionCreateInfo punchInfo{XR_TYPE_ACTION_CREATE_INFO};
        punchInfo.actionType = XR_ACTION_TYPE_FLOAT_INPUT;
        std::strncpy(punchInfo.actionName, "punch", XR_MAX_ACTION_NAME_SIZE - 1);
        std::strncpy(punchInfo.localizedActionName, "Punch", XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
        punchInfo.countSubactionPaths = 1;
        punchInfo.subactionPaths = rightHand;
        if (!XrOk(xrCreateAction(actionSet_, &punchInfo, &punchAction_), "xrCreateAction(punch)")) return false;

        XrPath profilePath = XR_NULL_PATH, movePath = XR_NULL_PATH, punchPath = XR_NULL_PATH;
        if (!XrOk(xrStringToPath(instance_, "/interaction_profiles/oculus/touch_controller", &profilePath),
                  "Touch controller profile path") ||
            !XrOk(xrStringToPath(instance_, "/user/hand/left/input/thumbstick", &movePath),
                  "left stick path") ||
            !XrOk(xrStringToPath(instance_, "/user/hand/right/input/trigger/value", &punchPath),
                  "right trigger path")) return false;
        const XrActionSuggestedBinding bindings[] = {{moveAction_, movePath}, {punchAction_, punchPath}};
        XrInteractionProfileSuggestedBinding suggestions{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        suggestions.interactionProfile = profilePath;
        suggestions.countSuggestedBindings = 2;
        suggestions.suggestedBindings = bindings;
        if (!XrOk(xrSuggestInteractionProfileBindings(instance_, &suggestions),
                  "xrSuggestInteractionProfileBindings")) return false;

        XrSessionActionSetsAttachInfo attachInfo{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attachInfo.countActionSets = 1;
        attachInfo.actionSets = &actionSet_;
        return XrOk(xrAttachSessionActionSets(session_, &attachInfo), "xrAttachSessionActionSets");
    }

    bool CreateSwapchains() {
        uint32_t formatCount = 0;
        if (!XrOk(xrEnumerateSwapchainFormats(session_, 0, &formatCount, nullptr),
                  "xrEnumerateSwapchainFormats(count)")) return false;
        std::vector<int64_t> formats(formatCount);
        if (formats.empty()) {
            LOGE("OpenXR runtime reported no swapchain formats");
            return false;
        }
        if (!XrOk(xrEnumerateSwapchainFormats(session_, formatCount, &formatCount, formats.data()),
                  "xrEnumerateSwapchainFormats")) return false;
        int64_t selectedFormat = formats.front();
        for (int64_t format : formats) {
            if (format == GL_RGBA8 || format == GL_SRGB8_ALPHA8) {
                selectedFormat = format;
                break;
            }
        }

        swapchains_.resize(2);
        for (Swapchain& swapchain : swapchains_) {
            swapchain.width = static_cast<int32_t>(viewWidth_);
            swapchain.height = static_cast<int32_t>(viewHeight_);
            XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
            info.format = selectedFormat;
            info.sampleCount = 1;
            info.width = viewWidth_;
            info.height = viewHeight_;
            info.faceCount = 1;
            info.arraySize = 1;
            info.mipCount = 1;
            if (!XrOk(xrCreateSwapchain(session_, &info, &swapchain.handle), "xrCreateSwapchain")) return false;
            uint32_t imageCount = 0;
            if (!XrOk(xrEnumerateSwapchainImages(swapchain.handle, 0, &imageCount, nullptr),
                      "xrEnumerateSwapchainImages(count)")) return false;
            swapchain.images.resize(imageCount);
            for (auto& image : swapchain.images) image = {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR};
            if (!XrOk(xrEnumerateSwapchainImages(
                          swapchain.handle, imageCount, &imageCount,
                          reinterpret_cast<XrSwapchainImageBaseHeader*>(swapchain.images.data())),
                      "xrEnumerateSwapchainImages")) return false;

            swapchain.framebuffers.resize(imageCount);
            swapchain.depthBuffers.resize(imageCount);
            glGenFramebuffers(imageCount, swapchain.framebuffers.data());
            glGenRenderbuffers(imageCount, swapchain.depthBuffers.data());
            for (uint32_t i = 0; i < imageCount; ++i) {
                glBindFramebuffer(GL_FRAMEBUFFER, swapchain.framebuffers[i]);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                       swapchain.images[i].image, 0);
                glBindRenderbuffer(GL_RENDERBUFFER, swapchain.depthBuffers[i]);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24,
                                      swapchain.width, swapchain.height);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER,
                                          swapchain.depthBuffers[i]);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                    LOGE("OpenXR swapchain framebuffer is incomplete");
                    return false;
                }
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return true;
    }

    void PollXrEvents() {
        XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
        while (xrPollEvent(instance_, &event) == XR_SUCCESS) {
            if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                const auto* state = reinterpret_cast<const XrEventDataSessionStateChanged*>(&event);
                if (state->state == XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo beginInfo{XR_TYPE_SESSION_BEGIN_INFO};
                    beginInfo.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    if (XrOk(xrBeginSession(session_, &beginInfo), "xrBeginSession")) sessionRunning_ = true;
                } else if (state->state == XR_SESSION_STATE_STOPPING) {
                    xrEndSession(session_);
                    sessionRunning_ = false;
                } else if (state->state == XR_SESSION_STATE_EXITING ||
                           state->state == XR_SESSION_STATE_LOSS_PENDING) {
                    exitRequested_ = true;
                }
            }
            event = {XR_TYPE_EVENT_DATA_BUFFER};
        }
    }

    void ReadActions(float& moveX, float& moveY, bool& punch) {
        XrActiveActionSet active{actionSet_, XR_NULL_PATH};
        XrActionsSyncInfo syncInfo{XR_TYPE_ACTIONS_SYNC_INFO};
        syncInfo.countActiveActionSets = 1;
        syncInfo.activeActionSets = &active;
        if (XR_FAILED(xrSyncActions(session_, &syncInfo))) return;

        XrActionStateGetInfo moveGet{XR_TYPE_ACTION_STATE_GET_INFO};
        moveGet.action = moveAction_;
        moveGet.subactionPath = leftHand_;
        XrActionStateVector2f moveState{XR_TYPE_ACTION_STATE_VECTOR2F};
        if (XR_SUCCEEDED(xrGetActionStateVector2f(session_, &moveGet, &moveState)) && moveState.isActive) {
            moveX = moveState.currentState.x;
            moveY = moveState.currentState.y;
        }

        XrActionStateGetInfo punchGet{XR_TYPE_ACTION_STATE_GET_INFO};
        punchGet.action = punchAction_;
        punchGet.subactionPath = rightHand_;
        XrActionStateFloat punchState{XR_TYPE_ACTION_STATE_FLOAT};
        if (XR_SUCCEEDED(xrGetActionStateFloat(session_, &punchGet, &punchState)) && punchState.isActive) {
            const bool down = punchState.currentState > 0.72f;
            punch = down && !punchDown_;
            punchDown_ = down;
        } else {
            punchDown_ = false;
        }
    }

    void RenderFrame() {
        XrFrameWaitInfo waitInfo{XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState frameState{XR_TYPE_FRAME_STATE};
        if (!XrOk(xrWaitFrame(session_, &waitInfo, &frameState), "xrWaitFrame")) return;
        XrFrameBeginInfo beginInfo{XR_TYPE_FRAME_BEGIN_INFO};
        if (!XrOk(xrBeginFrame(session_, &beginInfo), "xrBeginFrame")) return;

        float moveX = 0, moveY = 0;
        bool punch = false;
        ReadActions(moveX, moveY, punch);

        std::array<XrView, 2> views{{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}}};
        XrViewLocateInfo locateInfo{XR_TYPE_VIEW_LOCATE_INFO};
        locateInfo.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        locateInfo.displayTime = frameState.predictedDisplayTime;
        locateInfo.space = space_;
        XrViewState viewState{XR_TYPE_VIEW_STATE};
        uint32_t viewCount = 0;
        if (!XrOk(xrLocateViews(session_, &locateInfo, &viewState,
                                static_cast<uint32_t>(views.size()), &viewCount, views.data()),
                  "xrLocateViews")) {
            XrFrameEndInfo endInfo{XR_TYPE_FRAME_END_INFO};
            endInfo.displayTime = frameState.predictedDisplayTime;
            endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
            xrEndFrame(session_, &endInfo);
            return;
        }
        if (viewCount != views.size()) {
            XrFrameEndInfo endInfo{XR_TYPE_FRAME_END_INFO};
            endInfo.displayTime = frameState.predictedDisplayTime;
            endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
            xrEndFrame(session_, &endInfo);
            return;
        }

        Vec3 headForward = RotateByQuaternion(views[0].pose.orientation, {0, 0, -1});
        const float dt = std::clamp(static_cast<float>(frameState.predictedDisplayPeriod) / 1.0e9f,
                                    0.001f, 0.05f);
        game_.Update(dt, moveX, moveY, headForward, punch);

        std::array<XrCompositionLayerProjectionView, 2> projectionViews{};
        bool renderSucceeded = true;
        for (uint32_t eye = 0; eye < 2; ++eye) {
            Swapchain& swapchain = swapchains_[eye];
            uint32_t imageIndex = 0;
            XrSwapchainImageAcquireInfo acquireInfo{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            if (!XrOk(xrAcquireSwapchainImage(swapchain.handle, &acquireInfo, &imageIndex),
                      "xrAcquireSwapchainImage")) {
                renderSucceeded = false;
                break;
            }
            XrSwapchainImageWaitInfo imageWait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
            imageWait.timeout = XR_INFINITE_DURATION;
            if (!XrOk(xrWaitSwapchainImage(swapchain.handle, &imageWait), "xrWaitSwapchainImage")) {
                XrSwapchainImageReleaseInfo releaseInfo{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                xrReleaseSwapchainImage(swapchain.handle, &releaseInfo);
                renderSucceeded = false;
                break;
            }

            glBindFramebuffer(GL_FRAMEBUFFER, swapchain.framebuffers[imageIndex]);
            glViewport(0, 0, swapchain.width, swapchain.height);
            glEnable(GL_DEPTH_TEST);
            glClearColor(1, 1, 1, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            const Matrix vp = Multiply(Projection(views[eye].fov),
                                       ViewMatrix(views[eye].pose, game_.PlayerPosition()));
            std::vector<Vertex> vertices;
            vertices.reserve(1800);
            const Vec3 headPosition{
                game_.PlayerPosition().x + views[eye].pose.position.x,
                game_.PlayerPosition().y + views[eye].pose.position.y,
                game_.PlayerPosition().z + views[eye].pose.position.z,
            };
            game_.BuildScene(vertices, headPosition, headForward);
            glUseProgram(program_);
            glUniformMatrix4fv(mvpLocation_, 1, GL_FALSE, vp.m);
            glBindVertexArray(vao_);
            glBindBuffer(GL_ARRAY_BUFFER, vbo_);
            glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STREAM_DRAW);
            glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(vertices.size()));
            glBindVertexArray(0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);

            XrSwapchainImageReleaseInfo releaseInfo{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
            if (!XrOk(xrReleaseSwapchainImage(swapchain.handle, &releaseInfo), "xrReleaseSwapchainImage")) {
                renderSucceeded = false;
                break;
            }
            projectionViews[eye] = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
            projectionViews[eye].pose = views[eye].pose;
            projectionViews[eye].fov = views[eye].fov;
            projectionViews[eye].subImage.swapchain = swapchain.handle;
            projectionViews[eye].subImage.imageRect.extent = {swapchain.width, swapchain.height};
            projectionViews[eye].subImage.imageArrayIndex = 0;
        }

        XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        layer.space = space_;
        layer.viewCount = static_cast<uint32_t>(projectionViews.size());
        layer.views = projectionViews.data();
        const XrCompositionLayerBaseHeader* layers[] = {
            reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer),
        };
        XrFrameEndInfo endInfo{XR_TYPE_FRAME_END_INFO};
        endInfo.displayTime = frameState.predictedDisplayTime;
        endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        endInfo.layerCount = frameState.shouldRender && renderSucceeded ? 1 : 0;
        endInfo.layers = frameState.shouldRender && renderSucceeded ? layers : nullptr;
        XrOk(xrEndFrame(session_, &endInfo), "xrEndFrame");
    }

    void Shutdown() {
        for (Swapchain& swapchain : swapchains_) {
            if (!swapchain.framebuffers.empty()) glDeleteFramebuffers(swapchain.framebuffers.size(), swapchain.framebuffers.data());
            if (!swapchain.depthBuffers.empty()) glDeleteRenderbuffers(swapchain.depthBuffers.size(), swapchain.depthBuffers.data());
            if (swapchain.handle != XR_NULL_HANDLE) xrDestroySwapchain(swapchain.handle);
        }
        swapchains_.clear();
        if (space_ != XR_NULL_HANDLE) xrDestroySpace(space_);
        if (session_ != XR_NULL_HANDLE) xrDestroySession(session_);
        if (actionSet_ != XR_NULL_HANDLE) xrDestroyActionSet(actionSet_);
        if (instance_ != XR_NULL_HANDLE) xrDestroyInstance(instance_);
        if (program_) glDeleteProgram(program_);
        if (vbo_) glDeleteBuffers(1, &vbo_);
        if (vao_) glDeleteVertexArrays(1, &vao_);
        if (display_ != EGL_NO_DISPLAY) {
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (context_ != EGL_NO_CONTEXT) eglDestroyContext(display_, context_);
            if (surface_ != EGL_NO_SURFACE) eglDestroySurface(display_, surface_);
            eglTerminate(display_);
        }
        display_ = EGL_NO_DISPLAY;
    }

    android_app* app_;
    Game game_;
    XrInstance instance_ = XR_NULL_HANDLE;
    XrSystemId system_ = XR_NULL_SYSTEM_ID;
    XrSession session_ = XR_NULL_HANDLE;
    XrSpace space_ = XR_NULL_HANDLE;
    XrActionSet actionSet_ = XR_NULL_HANDLE;
    XrAction moveAction_ = XR_NULL_HANDLE;
    XrAction punchAction_ = XR_NULL_HANDLE;
    XrPath leftHand_ = XR_NULL_PATH;
    XrPath rightHand_ = XR_NULL_PATH;
    std::vector<Swapchain> swapchains_;
    uint32_t viewWidth_ = 0;
    uint32_t viewHeight_ = 0;
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLConfig config_ = nullptr;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLint mvpLocation_ = -1;
    bool resumed_ = false;
    bool sessionRunning_ = false;
    bool exitRequested_ = false;
    bool punchDown_ = false;
};

}  // namespace

extern "C" void android_main(android_app* app) {
    QuestApp quest(app);
    quest.Run();
}
