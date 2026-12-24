// A template with a virtual function, for tests/cosmo/rust_link_check.sh.
// Each object that uses Box<int> has its vtable in a COMDAT group.
template <class T> struct Box {
    T value;
    explicit Box(T v) : value(v) {}
    virtual ~Box() {}
    virtual T get() { return value; }
};
