#ifdef __linux__
#include "portal_dbus.hpp"
#include <dlfcn.h>
#include <mutex>
#include <utility>

namespace openxmb::integrations::dbus {
namespace {
// Opaque stand-ins; real sizes: DBusError 32 bytes, DBusMessageIter 88 bytes on LP64.
struct ErrorStorage { alignas(8) unsigned char bytes[64]; };
struct IterStorage { alignas(8) unsigned char bytes[128]; };
using Bool = std::uint32_t;
constexpr int type_string = 's', type_object_path = 'o', type_uint32 = 'u', type_uint64 = 't', type_boolean = 'b',
              type_array = 'a', type_dict_entry = 'e', type_struct = 'r', type_variant = 'v', type_signature = 'g';

struct Api {
  void (*error_init)(void*);
  void (*error_free)(void*);
  void* (*bus_get_private)(int, void*);
  void (*set_exit_on_disconnect)(void*, Bool);
  void (*connection_close)(void*);
  void (*connection_unref)(void*);
  const char* (*unique_name)(void*);
  void (*add_match)(void*, const char*, void*);
  int (*request_name)(void*, const char*, unsigned, void*);
  void* (*new_method_call)(const char*, const char*, const char*, const char*);
  void* (*new_method_return)(void*);
  void* (*new_signal)(const char*, const char*, const char*);
  void (*message_unref)(void*);
  void (*iter_init_append)(void*, void*);
  Bool (*iter_append_basic)(void*, int, const void*);
  Bool (*iter_open_container)(void*, int, const char*, void*);
  Bool (*iter_close_container)(void*, void*);
  void* (*send_with_reply_and_block)(void*, void*, int, void*);
  Bool (*send)(void*, void*, std::uint32_t*);
  void (*flush)(void*);
  Bool (*read_write)(void*, int);
  void* (*pop_message)(void*);
  int (*message_get_type)(void*);
  const char* (*get_path)(void*);
  const char* (*get_interface)(void*);
  const char* (*get_member)(void*);
  const char* (*get_sender)(void*);
  const char* (*get_error_name)(void*);
  Bool (*iter_init)(void*, void*);
  int (*iter_arg_type)(void*);
  void (*iter_get_basic)(void*, void*);
  Bool (*iter_next)(void*);
  void (*iter_recurse)(void*, void*);
  Bool (*threads_init_default)();
};
const Api* load() {
  static const Api* api = [] () -> const Api* {
    void* module = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    if (!module) module = dlopen("libdbus-1.so", RTLD_NOW | RTLD_LOCAL);
    if (!module) return nullptr;
    static Api table{};
    bool ok = true;
    const auto bind = [&](auto& slot, const char* name) {
      slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(dlsym(module, name));
      ok = ok && slot != nullptr;
    };
    bind(table.error_init, "dbus_error_init");
    bind(table.error_free, "dbus_error_free");
    bind(table.bus_get_private, "dbus_bus_get_private");
    bind(table.set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect");
    bind(table.connection_close, "dbus_connection_close");
    bind(table.connection_unref, "dbus_connection_unref");
    bind(table.unique_name, "dbus_bus_get_unique_name");
    bind(table.add_match, "dbus_bus_add_match");
    bind(table.request_name, "dbus_bus_request_name");
    bind(table.new_method_call, "dbus_message_new_method_call");
    bind(table.new_method_return, "dbus_message_new_method_return");
    bind(table.new_signal, "dbus_message_new_signal");
    bind(table.message_unref, "dbus_message_unref");
    bind(table.iter_init_append, "dbus_message_iter_init_append");
    bind(table.iter_append_basic, "dbus_message_iter_append_basic");
    bind(table.iter_open_container, "dbus_message_iter_open_container");
    bind(table.iter_close_container, "dbus_message_iter_close_container");
    bind(table.send_with_reply_and_block, "dbus_connection_send_with_reply_and_block");
    bind(table.send, "dbus_connection_send");
    bind(table.flush, "dbus_connection_flush");
    bind(table.read_write, "dbus_connection_read_write");
    bind(table.pop_message, "dbus_connection_pop_message");
    bind(table.message_get_type, "dbus_message_get_type");
    bind(table.get_path, "dbus_message_get_path");
    bind(table.get_interface, "dbus_message_get_interface");
    bind(table.get_member, "dbus_message_get_member");
    bind(table.get_sender, "dbus_message_get_sender");
    bind(table.get_error_name, "dbus_message_get_error_name");
    bind(table.iter_init, "dbus_message_iter_init");
    bind(table.iter_arg_type, "dbus_message_iter_get_arg_type");
    bind(table.iter_get_basic, "dbus_message_iter_get_basic");
    bind(table.iter_next, "dbus_message_iter_next");
    bind(table.iter_recurse, "dbus_message_iter_recurse");
    bind(table.threads_init_default, "dbus_threads_init_default");
    if (!ok) { dlclose(module); return nullptr; }
    table.threads_init_default();
    return &table;
  }();
  return api;
}
struct DbusError {
  ErrorStorage storage{};
  DbusError() { if (const auto* a = load()) a->error_init(&storage); }
  ~DbusError() { if (const auto* a = load()) a->error_free(&storage); }
  DbusError(const DbusError&) = delete;
  DbusError& operator=(const DbusError&) = delete;
  [[nodiscard]] std::string text() const {
    const char* name = *reinterpret_cast<const char* const*>(storage.bytes);
    const char* message = *reinterpret_cast<const char* const*>(storage.bytes + sizeof(void*));
    std::string out = name ? name : "";
    if (message && *message) out += out.empty() ? message : std::string(": ") + message;
    return out.empty() ? "unknown D-Bus error" : out;
  }
};
std::string text(const char* value) { return value ? value : ""; }
bool append_dict(void* parent, int container, const std::vector<Message::Option>& options) {
  const auto* a = load();
  IterStorage array{};
  if (!a->iter_open_container(parent, container, "{sv}", &array)) return false;
  for (const auto& [key, value] : options) {
    IterStorage entry{}, variant{};
    if (!a->iter_open_container(&array, type_dict_entry, nullptr, &entry)) return false;
    const char* key_text = key.c_str();
    if (!a->iter_append_basic(&entry, type_string, &key_text)) return false;
    bool ok = false;
    if (const auto* string = std::get_if<std::string>(&value)) {
      const char* raw = string->c_str();
      ok = a->iter_open_container(&entry, type_variant, "s", &variant) && a->iter_append_basic(&variant, type_string, &raw);
    } else if (const auto* flag = std::get_if<bool>(&value)) {
      const Bool raw = *flag ? 1 : 0;
      ok = a->iter_open_container(&entry, type_variant, "b", &variant) && a->iter_append_basic(&variant, type_boolean, &raw);
    } else {
      const std::uint32_t raw = std::get<std::uint32_t>(value);
      ok = a->iter_open_container(&entry, type_variant, "u", &variant) && a->iter_append_basic(&variant, type_uint32, &raw);
    }
    if (!ok || !a->iter_close_container(&entry, &variant) || !a->iter_close_container(&array, &entry)) return false;
  }
  return a->iter_close_container(parent, &array) != 0;
}
} // namespace

bool available() { return load() != nullptr; }

Message& Message::operator=(Message&& other) noexcept {
  if (this != &other) {
    if (raw_) load()->message_unref(raw_);
    raw_ = std::exchange(other.raw_, nullptr);
  }
  return *this;
}
Message::~Message() { if (raw_) load()->message_unref(raw_); }
Message Message::method_call(const char* destination, const char* path, const char* interface_name, const char* member) {
  const auto* a = load();
  return Message(a ? a->new_method_call(destination, path, interface_name, member) : nullptr);
}
Message Message::method_return(const Message& call) {
  const auto* a = load();
  return Message(a ? a->new_method_return(call.raw()) : nullptr);
}
Message Message::signal(const char* path, const char* interface_name, const char* member) {
  const auto* a = load();
  return Message(a ? a->new_signal(path, interface_name, member) : nullptr);
}
MessageType Message::type() const { return raw_ ? static_cast<MessageType>(load()->message_get_type(raw_)) : MessageType::invalid; }
std::string Message::path() const { return raw_ ? text(load()->get_path(raw_)) : std::string{}; }
std::string Message::interface_name() const { return raw_ ? text(load()->get_interface(raw_)) : std::string{}; }
std::string Message::member() const { return raw_ ? text(load()->get_member(raw_)) : std::string{}; }
std::string Message::sender() const { return raw_ ? text(load()->get_sender(raw_)) : std::string{}; }
std::string Message::error_name() const { return raw_ ? text(load()->get_error_name(raw_)) : std::string{}; }
bool Message::is_signal(std::string_view interface_name_, std::string_view member_) const {
  return type() == MessageType::signal && interface_name() == interface_name_ && member() == member_;
}
bool Message::is_call(std::string_view interface_name_, std::string_view member_) const {
  return type() == MessageType::method_call && interface_name() == interface_name_ && member() == member_;
}
bool Message::append_string(std::string_view value) {
  if (!raw_) return false;
  const std::string owned(value);
  const char* raw = owned.c_str();
  IterStorage it{};
  load()->iter_init_append(raw_, &it);
  return load()->iter_append_basic(&it, type_string, &raw) != 0;
}
bool Message::append_object_path(std::string_view value) {
  if (!raw_) return false;
  const std::string owned(value);
  const char* raw = owned.c_str();
  IterStorage it{};
  load()->iter_init_append(raw_, &it);
  return load()->iter_append_basic(&it, type_object_path, &raw) != 0;
}
bool Message::append_uint32(std::uint32_t value) {
  if (!raw_) return false;
  IterStorage it{};
  load()->iter_init_append(raw_, &it);
  return load()->iter_append_basic(&it, type_uint32, &value) != 0;
}
bool Message::append_uint64(std::uint64_t value) {
  if (!raw_) return false;
  IterStorage it{};
  load()->iter_init_append(raw_, &it);
  return load()->iter_append_basic(&it, type_uint64, &value) != 0;
}
bool Message::append_options(const std::vector<Option>& options) {
  if (!raw_) return false;
  IterStorage it{};
  load()->iter_init_append(raw_, &it);
  return append_dict(&it, type_array, options);
}
bool Message::append_shortcuts(const std::vector<Shortcut>& shortcuts) {
  if (!raw_) return false;
  const auto* a = load();
  IterStorage it{}, array{};
  a->iter_init_append(raw_, &it);
  if (!a->iter_open_container(&it, type_array, "(sa{sv})", &array)) return false;
  for (const auto& shortcut : shortcuts) {
    IterStorage entry{};
    if (!a->iter_open_container(&array, type_struct, nullptr, &entry)) return false;
    const char* id = shortcut.id.c_str();
    if (!a->iter_append_basic(&entry, type_string, &id)) return false;
    if (!append_dict(&entry, type_array,
          {{"description", shortcut.description}, {"preferred_trigger", shortcut.preferred_trigger}})) return false;
    if (!a->iter_close_container(&array, &entry)) return false;
  }
  return a->iter_close_container(&it, &array) != 0;
}

Reader::Reader(const Message& message) {
  const auto* a = load();
  valid_ = a && message && a->iter_init(message.raw(), storage_) != 0;
}
int Reader::type() const { return valid_ ? load()->iter_arg_type(const_cast<unsigned char*>(storage_)) : 0; }
bool Reader::next() { return valid_ && load()->iter_next(storage_) != 0; }
Reader Reader::recurse() const {
  Reader child;
  const int kind = type();
  if (kind == type_array || kind == type_variant || kind == type_struct || kind == type_dict_entry) {
    load()->iter_recurse(const_cast<unsigned char*>(storage_), child.storage_);
    child.valid_ = true;
  }
  return child;
}
std::string Reader::string() const {
  const int kind = type();
  if (kind != type_string && kind != type_object_path && kind != type_signature) return {};
  const char* value = nullptr;
  load()->iter_get_basic(const_cast<unsigned char*>(storage_), &value);
  return text(value);
}
std::uint32_t Reader::uint32() const {
  if (type() != type_uint32) return 0;
  std::uint32_t value{};
  load()->iter_get_basic(const_cast<unsigned char*>(storage_), &value);
  return value;
}
bool Reader::boolean() const {
  if (type() != type_boolean) return false;
  Bool value{};
  load()->iter_get_basic(const_cast<unsigned char*>(storage_), &value);
  return value != 0;
}

const std::string* Response::find(std::string_view key) const {
  for (const auto& [name, value] : results) if (name == key) return &value;
  return nullptr;
}
Response parse_response(const Message& signal) {
  Response out;
  Reader body(signal);
  if (!body.valid() || body.type() != type_uint32) { out.message = "Malformed portal response."; return out; }
  out.code = body.uint32();
  out.ok = out.code == 0;
  if (!out.ok) out.message = out.code == 1 ? "The desktop portal request was cancelled." : "The desktop portal request failed.";
  if (!body.next() || body.type() != type_array) return out;
  for (Reader dict = body.recurse(); dict.valid() && dict.type() == type_dict_entry; ) {
    Reader entry = dict.recurse();
    const std::string key = entry.string();
    if (entry.next() && entry.type() == type_variant) {
      const Reader value = entry.recurse();
      switch (value.type()) {
      case type_string: case type_object_path: out.results.emplace_back(key, value.string()); break;
      case type_uint32: out.results.emplace_back(key, std::to_string(value.uint32())); break;
      default: break;
      }
    }
    if (!dict.next()) break;
  }
  return out;
}

Connection::~Connection() {
  if (raw_) {
    const auto* a = load();
    a->connection_close(raw_);
    a->connection_unref(raw_);
  }
}
std::unique_ptr<Connection> Connection::session(std::string& error) {
  const auto* a = load();
  if (!a) { error = "libdbus-1 is not installed."; return nullptr; }
  DbusError failure;
  void* raw = a->bus_get_private(0 /* DBUS_BUS_SESSION */, &failure.storage);
  if (!raw) { error = "The D-Bus session bus is unavailable: " + failure.text(); return nullptr; }
  a->set_exit_on_disconnect(raw, 0);
  std::unique_ptr<Connection> out(new Connection);
  out->raw_ = raw;
  return out;
}
std::string Connection::unique_name() const { return text(load()->unique_name(raw_)); }
bool Connection::add_match(const std::string& rule, std::string& error) {
  DbusError failure;
  load()->add_match(raw_, rule.c_str(), &failure.storage);
  // add_match reports through the error only when the bus replied with one.
  const char* name = *reinterpret_cast<const char* const*>(failure.storage.bytes);
  if (name) { error = failure.text(); return false; }
  return true;
}
bool Connection::request_name(const char* name, std::string& error) {
  DbusError failure;
  const int result = load()->request_name(raw_, name, 0, &failure.storage);
  if (result != 1 /* PRIMARY_OWNER */) { error = result < 0 ? failure.text() : "The bus name is already owned."; return false; }
  return true;
}
Message Connection::call(const Message& message, int timeout_ms, std::string& error) {
  DbusError failure;
  void* reply = load()->send_with_reply_and_block(raw_, message.raw(), timeout_ms, &failure.storage);
  if (!reply) { error = failure.text(); return {}; }
  return Message(reply);
}
bool Connection::send(const Message& message) {
  const bool ok = load()->send(raw_, message.raw(), nullptr) != 0;
  load()->flush(raw_);
  return ok;
}
bool Connection::pump(int timeout_ms) { return load()->read_write(raw_, timeout_ms) != 0; }
Message Connection::pop() { return Message(load()->pop_message(raw_)); }
} // namespace openxmb::integrations::dbus
#endif
