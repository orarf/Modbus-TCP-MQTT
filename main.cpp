#include <cstdio>
#include <cstdint>
#include <sstream>
#include <string>
#include <thread>
#include <chrono>
#include <iostream>
#include <cmath>

extern "C" {
    #include <modbus/modbus.h>
    #include <MQTTClient.h>
}

#ifdef _WIN32
#include <conio.h>
inline bool is_quit_pressed(char &ch) {
    if (_kbhit()) {
        ch = static_cast<char>(_getch());
        return ch == 'q' || ch == 'Q';
    }
    return false;
}
#else
#include <unistd.h>
#include <termios.h>
#include <fcntl.h>

int kbhit() {
    termios oldt{}, newt{};
    tcgetattr(STDIN_FILENO, &oldt);
    newt = oldt;
    newt.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &newt);

    int oldf = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, oldf | O_NONBLOCK);

    int ch = getchar();

    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    fcntl(STDIN_FILENO, F_SETFL, oldf);

    if (ch != EOF) {
        ungetc(ch, stdin);
        return 1;
    }
    return 0;
}

inline bool is_quit_pressed(char &ch) {
    if (kbhit()) {
        ch = static_cast<char>(getchar());
        return ch == 'q' || ch == 'Q';
    }
    return false;
}
#endif

// แปลง 2 regs → float (big-endian)
float regs_to_float_be(uint16_t hi, uint16_t lo) {
    union {
        uint32_t i;
        float    f;
    } u;
    u.i = (static_cast<uint32_t>(hi) << 16) | lo;
    return u.f;
}

// แสดง JSON แบบสวยบน Console
std::string pretty_json(const std::string &raw) {
    std::stringstream ss;
    int indent = 0;
    bool in_quotes = false;

    for (char c : raw) {
        if (c == '\"') {
            in_quotes = !in_quotes;
            ss << c;
        } else if (!in_quotes && (c == '{' || c == '[')) {
            ss << c << "\n" << std::string(++indent * 2, ' ');
        } else if (!in_quotes && (c == '}' || c == ']')) {
            ss << "\n" << std::string(--indent * 2, ' ') << c;
        } else if (!in_quotes && c == ',') {
            ss << c << ",\n" << std::string(indent * 2, ' ');
        } else {
            ss << c;
        }
    }
    return ss.str();
}

// ฟังก์ชันเชื่อมต่อ MQTT
bool mqtt_connect(MQTTClient &cli, const char* token) {
    MQTTClient_connectOptions opts = MQTTClient_connectOptions_initializer;
    opts.keepAliveInterval = 60;
    opts.cleansession = 1;
    opts.username = token;

    int rc = MQTTClient_connect(cli, &opts);
    if (rc != MQTTCLIENT_SUCCESS) {
        std::cout << "MQTT connect failed, rc=" << rc << std::endl;
        return false;
    }
    std::cout << "MQTT connected!" << std::endl;
    return true;
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    // ----- Modbus -----
    const char* mb_ip   = "192.168.100.28";
    int         mb_port = 502;

    modbus_t* ctx = modbus_new_tcp(mb_ip, mb_port);
    if (!ctx) { fprintf(stderr,"Unable to allocate libmodbus context\n"); return 1; }
    if (modbus_set_slave(ctx, 1) == -1) { fprintf(stderr,"modbus_set_slave failed: %s\n", modbus_strerror(errno)); modbus_free(ctx); return 1; }
    if (modbus_connect(ctx) == -1) { fprintf(stderr,"Connection failed: %s\n", modbus_strerror(errno)); modbus_free(ctx); return 1; }

    int addresses[] = {2999, 3001, 3003, 3005, 3007, 3009};
    const char* names[] = {"Current A","Current B","Current C","Current N","Current G","Current AVG"};
    int count = sizeof(addresses)/sizeof(addresses[0]);
    uint16_t regs[2]{};

    // ----- MQTT -----
    const char* tb_server = "tcp://thingsboard.tricommtha.com:1883";
    const char* clientId  = "modbus-libmodbus-1";
    const char* token     = "Oalil8rRoURFDLs1IW8V";
    const char* topic     = "v1/devices/me/telemetry";

    MQTTClient cli;
    MQTTClient_create(&cli, tb_server, clientId, MQTTCLIENT_PERSISTENCE_NONE, nullptr);

    if (!mqtt_connect(cli, token)) return 1;

    std::cout << "กด 'q' เพื่อออก\n";
    char ch = 0;

    while (true) {
        if (!MQTTClient_isConnected(&cli)) {
            std::cout << "MQTT disconnected. Reconnecting...\n";
            int retry = 5;
            while (!mqtt_connect(cli, token)) {
                std::cout << "Retry in " << retry << " seconds...\n";
                std::this_thread::sleep_for(std::chrono::seconds(retry));
                retry = std::min(retry*2,30);
            }
        }

        std::stringstream json;
        json << "{";
        for (int i=0;i<count;i++) {
            int rc = modbus_read_registers(ctx, addresses[i], 2, regs);
            float value = (rc==2)? regs_to_float_be(regs[0],regs[1]) : 0.0f;
            json << "\"" << names[i] << "\":" << value;
            if (i<count-1) json << ", ";
            if (rc != 2) std::cout << names[i] << " Modbus error: " << modbus_strerror(errno) << std::endl;
        }
        json << "}";

        std::string payload = json.str();
        std::cout << "Publish JSON:\n" << pretty_json(payload) << std::endl;

        MQTTClient_message msg = MQTTClient_message_initializer;
        msg.payload = (void*)payload.c_str();
        msg.payloadlen = payload.size();
        msg.qos = 1;
        msg.retained = 0;
        MQTTClient_deliveryToken tokenID;
        int rc = MQTTClient_publishMessage(cli, topic, &msg, &tokenID);
        if (rc != MQTTCLIENT_SUCCESS) std::cout << "Publish failed, rc=" << rc << std::endl;
        else MQTTClient_waitForCompletion(cli, tokenID, 1000);

        std::this_thread::sleep_for(std::chrono::seconds(2));
        if (is_quit_pressed(ch)) break;
    }

    MQTTClient_disconnect(cli,1000);
    MQTTClient_destroy(&cli);
    modbus_close(ctx);
    modbus_free(ctx);

    return 0;
}
