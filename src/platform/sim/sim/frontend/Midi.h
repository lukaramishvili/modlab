#pragma once

#include "RtMidi.h"

#include <unordered_map>
#include <string>
#include <memory>
#include <functional>
#include <deque>
#include <mutex>

#include <cstdint>

namespace sim {

class Midi {
public:
    class Port {
    public:
        typedef std::function<void(const std::vector<uint8_t> &message)> RecvHandler;
        typedef std::function<void()> ConnectHandler;
        typedef std::function<void()> DisconnectHandler;

        Port(
            const std::string &portIn,
            const std::string &portOut,
            RecvHandler recvHandler
        ) : _portIn(portIn), _portOut(portOut), _recvHandler(recvHandler) {}

        Port(
            const std::string &portIn,
            const std::string &portOut,
            RecvHandler recvHandler,
            ConnectHandler connectHandler,
            DisconnectHandler disconnectHandler
        ) : _portIn(portIn), _portOut(portOut), _recvHandler(recvHandler), _connectHandler(connectHandler), _disconnectHandler(disconnectHandler) {}

        bool isOpen() const { return _open; }

        // If the configured output port isn't there, send to a virtual output
        // port with this name instead (CoreMIDI / ALSA), created on first need.
        void setVirtualOutput(const std::string &name) { _virtualOutName = name; }

        bool send(uint8_t data);
        bool send(const uint8_t *data, size_t length);

        void update();

        void notifyError();
        void receive(const std::vector<uint8_t> &message);

    private:
        void open();
        void close();
        void openVirtualOutput();

        std::string _portIn;
        std::string _portOut;
        RecvHandler _recvHandler;
        ConnectHandler _connectHandler;
        DisconnectHandler _disconnectHandler;

        bool _open = false;
        RtMidiIn _input;
        RtMidiOut _output;

        std::string _virtualOutName;
        std::unique_ptr<RtMidiOut> _virtualOutput;  // separate object: never closed while running
        bool _virtualOutputTried = false;

        bool _firstOpenAttempt = true;
        bool _error = false;

        std::deque<std::vector<uint8_t>> _recvQueue;
        std::mutex _recvQueueMutex;
    };

    Midi();

    void registerPort(std::shared_ptr<Port> port);

    void update();

    void dumpPorts();

private:
    std::vector<std::shared_ptr<Port>> _ports;
};

} // namespace sim
