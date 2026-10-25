#include "wifi_direct_network.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <chrono>
#include <thread>
#include <vector>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Devices.WiFiDirect.h>
#include <winrt/Windows.Security.Credentials.h>
#endif

namespace band3::lights::hotspot {

#ifdef _WIN32

namespace {

using namespace winrt::Windows::Devices::WiFiDirect;
using PublisherStatus = WiFiDirectAdvertisementPublisherStatus;
using namespace std::chrono_literals;

// how long Windows gets to start it
constexpr auto kStartWait = 20s;

// Windows' message without its line end and full stop (FailureText adds one)
std::string Message(const winrt::hresult_error& error) {
    std::string text = winrt::to_string(error.message());
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ' ||
                             text.back() == '.')) {
        text.pop_back();
    }
    return text;
}

// the runner's thread joins the multithreaded apartment once
void EnterApartment() {
    thread_local bool entered = false;
    if (entered) return;
    entered = true;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error&) {
        // already in one, which serves as well
    }
}

std::string Utf8(const wchar_t* text) {
    if (!text || !*text) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(size_t(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

}

struct WifiDirectNetwork::Impl {
    WiFiDirectAdvertisementPublisher publisher{nullptr};
    winrt::event_token status_token{};
    // the WiFiDirectError its last status change gave, -1 before one
    std::atomic<int> error{-1};
};

WifiDirectNetwork::WifiDirectNetwork() : impl_(std::make_unique<Impl>()) {}

WifiDirectNetwork::~WifiDirectNetwork() { Stop(); }

std::string WifiDirectNetwork::Start(const Config& config, const std::atomic<bool>& cancel) {
    Stop();
    EnterApartment();
    Impl& impl = *impl_;
    try {
        impl.publisher = WiFiDirectAdvertisementPublisher();
    } catch (const winrt::hresult_error& error) {
        return FailureText(StartFailure::kNoWifiDirect, Message(error));
    }
    try {
        const auto advertisement = impl.publisher.Advertisement();
        // a network of its own, not one that waits to be invited
        advertisement.IsAutonomousGroupOwnerEnabled(true);
        const auto legacy = advertisement.LegacySettings();
        legacy.IsEnabled(true);
        legacy.Ssid(winrt::to_hstring(config.name));
        winrt::Windows::Security::Credentials::PasswordCredential credential;
        credential.Password(winrt::to_hstring(config.password));
        legacy.Passphrase(credential);
        impl.error = -1;
        impl.status_token = impl.publisher.StatusChanged(
            [&impl](const WiFiDirectAdvertisementPublisher&,
                    const WiFiDirectAdvertisementPublisherStatusChangedEventArgs& args) {
                impl.error = int(args.Error());
            });
        impl.publisher.Start();
    } catch (const winrt::hresult_error& error) {
        Stop();
        return FailureText(StartFailure::kAborted, Message(error));
    }
    const auto deadline = std::chrono::steady_clock::now() + kStartWait;
    for (;;) {
        PublisherStatus status = PublisherStatus::Created;
        try {
            status = impl.publisher.Status();
        } catch (const winrt::hresult_error& error) {
            Stop();
            return FailureText(StartFailure::kAborted, Message(error));
        }
        if (status == PublisherStatus::Started) return {};
        if (status == PublisherStatus::Aborted || status == PublisherStatus::Stopped) {
            const int error = impl.error;
            Stop();
            if (error == int(WiFiDirectError::RadioNotAvailable)) return FailureText(StartFailure::kRadioOff, {});
            if (error == int(WiFiDirectError::ResourceInUse)) return FailureText(StartFailure::kInUse, {});
            return FailureText(StartFailure::kAborted, {});
        }
        if (cancel || std::chrono::steady_clock::now() >= deadline) {
            Stop();
            return cancel ? std::string() : FailureText(StartFailure::kTimedOut, {});
        }
        std::this_thread::sleep_for(100ms);
    }
}

void WifiDirectNetwork::Stop() {
    Impl& impl = *impl_;
    if (!impl.publisher) return;
    try {
        if (impl.status_token) impl.publisher.StatusChanged(impl.status_token);
        if (impl.publisher.Status() == PublisherStatus::Started) impl.publisher.Stop();
    } catch (const winrt::hresult_error&) {
    }
    impl.status_token = {};
    impl.publisher = nullptr;
}

bool WifiDirectNetwork::Running() const {
    if (!impl_->publisher) return false;
    try {
        return impl_->publisher.Status() == PublisherStatus::Started;
    } catch (const winrt::hresult_error&) {
        return false;
    }
}

std::string WifiDirectNetwork::Name() const {
    if (!impl_->publisher) return {};
    try {
        return winrt::to_string(impl_->publisher.Advertisement().LegacySettings().Ssid());
    } catch (const winrt::hresult_error&) {
        return {};
    }
}

std::optional<HotspotAddress> CurrentHotspotAddress() {
    constexpr ULONG kFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3 && result == ERROR_BUFFER_OVERFLOW; tries++) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_INET, kFlags, nullptr,
                                      reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != NO_ERROR) return std::nullopt;
    std::vector<Adapter> adapters;
    for (auto* a = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data()); a; a = a->Next) {
        Adapter adapter;
        adapter.description = Utf8(a->Description);
        adapter.up = a->OperStatus == IfOperStatusUp;
        for (const IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* in = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            adapter.addresses.push_back({ntohl(in->sin_addr.s_addr), int(u->OnLinkPrefixLength)});
        }
        adapters.push_back(std::move(adapter));
    }
    return FindHotspotAddress(adapters);
}

#else

struct WifiDirectNetwork::Impl {};
WifiDirectNetwork::WifiDirectNetwork() : impl_(std::make_unique<Impl>()) {}
WifiDirectNetwork::~WifiDirectNetwork() = default;
std::string WifiDirectNetwork::Start(const Config&, const std::atomic<bool>&) {
    return FailureText(StartFailure::kNoWifiDirect, "Windows only");
}
void WifiDirectNetwork::Stop() {}
bool WifiDirectNetwork::Running() const { return false; }
std::string WifiDirectNetwork::Name() const { return {}; }
std::optional<HotspotAddress> CurrentHotspotAddress() { return std::nullopt; }

#endif

}
