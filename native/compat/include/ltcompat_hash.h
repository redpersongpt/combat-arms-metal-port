/*
 * ltcompat_hash.h - MSVC <hash_map>/<hash_set> (stdext::) on top of std::unordered_*.
 *
 * MSVC's hash containers take ONE traits object that both hashes (`tr(key)`) and orders
 * (`tr(a, b)` == a < b), plus bucket_size/min_buckets enums (see stdext::hash_compare).
 * The adapters below split such a traits class into the hasher and the key-equality predicate
 * (a == b  <=>  !(a < b) && !(b < a)) that std::unordered_* wants.
 * Iteration order differs from MSVC (it is unspecified there too).
 */
#pragma once
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace stdext {

template <class Key, class Pred = std::less<Key> >
class hash_compare {
public:
    enum { bucket_size = 4, min_buckets = 8 };
    hash_compare() {}
    explicit hash_compare(Pred p) : comp(p) {}
    size_t operator()(const Key &k) const { return std::hash<Key>()(k); }
    bool operator()(const Key &a, const Key &b) const { return comp(a, b); }
protected: /* MSVC: derived traits classes use comp */
    Pred comp;
};

namespace ltcompat_detail {
template <class Tr> struct traits_hasher {
    Tr tr;
    template <class K> size_t operator()(const K &k) const { return tr(k); }
};
template <class Tr> struct traits_equal {
    Tr tr;
    template <class K> bool operator()(const K &a, const K &b) const { return !tr(a, b) && !tr(b, a); }
};
} // namespace ltcompat_detail

template <class Key, class T, class Tr = hash_compare<Key>,
          class Alloc = std::allocator<std::pair<const Key, T> > >
class hash_map : public std::unordered_map<Key, T, ltcompat_detail::traits_hasher<Tr>,
                                           ltcompat_detail::traits_equal<Tr>,
                                           typename std::allocator_traits<Alloc>::template rebind_alloc<std::pair<const Key, T> > > {
    /* MSVC accepted allocator<pair<Key,T>>; libc++ requires the exact value_type: rebind */
    typedef std::unordered_map<Key, T, ltcompat_detail::traits_hasher<Tr>,
                               ltcompat_detail::traits_equal<Tr>,
                               typename std::allocator_traits<Alloc>::template rebind_alloc<std::pair<const Key, T> > > base;
public:
    using base::base;
    hash_map() {}
};

template <class Key, class T, class Tr = hash_compare<Key>,
          class Alloc = std::allocator<std::pair<const Key, T> > >
class hash_multimap : public std::unordered_multimap<Key, T, ltcompat_detail::traits_hasher<Tr>,
                                                     ltcompat_detail::traits_equal<Tr>,
                                                     typename std::allocator_traits<Alloc>::template rebind_alloc<std::pair<const Key, T> > > {
    typedef std::unordered_multimap<Key, T, ltcompat_detail::traits_hasher<Tr>,
                                    ltcompat_detail::traits_equal<Tr>,
                                    typename std::allocator_traits<Alloc>::template rebind_alloc<std::pair<const Key, T> > > base;
public:
    using base::base;
    hash_multimap() {}
};

template <class Key, class Tr = hash_compare<Key>, class Alloc = std::allocator<Key> >
class hash_set : public std::unordered_set<Key, ltcompat_detail::traits_hasher<Tr>,
                                           ltcompat_detail::traits_equal<Tr>, Alloc> {
    typedef std::unordered_set<Key, ltcompat_detail::traits_hasher<Tr>,
                               ltcompat_detail::traits_equal<Tr>, Alloc> base;
public:
    using base::base;
    hash_set() {}
};

template <class Key, class Tr = hash_compare<Key>, class Alloc = std::allocator<Key> >
class hash_multiset : public std::unordered_multiset<Key, ltcompat_detail::traits_hasher<Tr>,
                                                     ltcompat_detail::traits_equal<Tr>, Alloc> {
    typedef std::unordered_multiset<Key, ltcompat_detail::traits_hasher<Tr>,
                                    ltcompat_detail::traits_equal<Tr>, Alloc> base;
public:
    using base::base;
    hash_multiset() {}
};

} // namespace stdext
