// SPDX-License-Identifier: BSD-2-Clause
// Минимальные RAII-обёртки для GLib-объектов (замена WTF::GRefPtr/GUniquePtr).
#pragma once

#include <glib-object.h>
#include <utility>
#include <wpe/wpe-platform.h>

template<typename T>
struct GRefTraits {
    static T* ref(T* p) { return static_cast<T*>(g_object_ref(p)); }
    static void unref(T* p) { g_object_unref(p); }
};

template<>
struct GRefTraits<WPEDRMDevice> {
    static WPEDRMDevice* ref(WPEDRMDevice* p) { return wpe_drm_device_ref(p); }
    static void unref(WPEDRMDevice* p) { wpe_drm_device_unref(p); }
};

template<>
struct GRefTraits<GPtrArray> {
    static GPtrArray* ref(GPtrArray* p) { return g_ptr_array_ref(p); }
    static void unref(GPtrArray* p) { g_ptr_array_unref(p); }
};

template<>
struct GRefTraits<GBytes> {
    static GBytes* ref(GBytes* p) { return g_bytes_ref(p); }
    static void unref(GBytes* p) { g_bytes_unref(p); }
};

template<typename T>
class GRef {
public:
    GRef() = default;
    GRef(std::nullptr_t) { }
    // Берёт дополнительную ссылку.
    GRef(T* p)
        : m_ptr(p ? GRefTraits<T>::ref(p) : nullptr) { }
    GRef(const GRef& o)
        : GRef(o.m_ptr) { }
    GRef(GRef&& o) noexcept
        : m_ptr(std::exchange(o.m_ptr, nullptr)) { }
    ~GRef() { clear(); }

    // Принимает уже существующую ссылку (transfer full).
    static GRef adopt(T* p)
    {
        GRef r;
        r.m_ptr = p;
        return r;
    }

    GRef& operator=(const GRef& o)
    {
        if (this != &o) {
            GRef tmp(o);
            std::swap(m_ptr, tmp.m_ptr);
        }
        return *this;
    }
    GRef& operator=(GRef&& o) noexcept
    {
        if (this != &o) {
            clear();
            m_ptr = std::exchange(o.m_ptr, nullptr);
        }
        return *this;
    }
    GRef& operator=(T* p)
    {
        GRef tmp(p);
        std::swap(m_ptr, tmp.m_ptr);
        return *this;
    }
    GRef& operator=(std::nullptr_t)
    {
        clear();
        return *this;
    }

    void clear()
    {
        if (auto* p = std::exchange(m_ptr, nullptr))
            GRefTraits<T>::unref(p);
    }

    T* get() const { return m_ptr; }
    T* leakRef() { return std::exchange(m_ptr, nullptr); }
    T* operator->() const { return m_ptr; }
    explicit operator bool() const { return m_ptr; }

private:
    T* m_ptr = nullptr;
};

// Владение GError с удобным выходным параметром.
class GErrorPtr {
public:
    GErrorPtr() = default;
    GErrorPtr(const GErrorPtr&) = delete;
    GErrorPtr& operator=(const GErrorPtr&) = delete;
    ~GErrorPtr() { g_clear_error(&m_error); }

    GError** out()
    {
        g_clear_error(&m_error);
        return &m_error;
    }
    GError* get() const { return m_error; }
    const char* message() const { return m_error ? m_error->message : "unknown error"; }
    explicit operator bool() const { return m_error; }

private:
    GError* m_error = nullptr;
};

// Помощник для GObject-типов с C++-приватными данными:
// приватная структура создаётся placement-new и уничтожается в finalize.
// Перед макросом нужно объявить `static void type_name##_class_setup(TypeName##Class*)`.
#define ARM_DEFINE_FINAL_TYPE(TypeName, type_name, PARENT_TYPE)                            \
    G_DEFINE_FINAL_TYPE_WITH_PRIVATE(TypeName, type_name, PARENT_TYPE)                     \
    static void type_name##_finalize(GObject* object)                                      \
    {                                                                                      \
        auto* self = reinterpret_cast<TypeName*>(object);                                  \
        self->priv->~TypeName##Private();                                                  \
        G_OBJECT_CLASS(type_name##_parent_class)->finalize(object);                        \
    }                                                                                      \
    static void type_name##_init(TypeName* self)                                           \
    {                                                                                      \
        void* mem = type_name##_get_instance_private(self);                                \
        self->priv = new (mem) TypeName##Private();                                        \
    }                                                                                      \
    static void type_name##_class_init(TypeName##Class* klass)                             \
    {                                                                                      \
        G_OBJECT_CLASS(klass)->finalize = type_name##_finalize;                            \
        type_name##_class_setup(klass);                                                    \
    }
