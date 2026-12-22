#ifndef CALICO_LAMBDA_CALLABLE
#define CALICO_LAMBDA_CALLABLE
#include <godot_cpp/variant/callable_custom.hpp>
#include <godot_cpp/templates/hashfuncs.hpp>
#include <utility>
#include <type_traits>
#include "calico/godot_types.h"

namespace calico
{
using godot::CallableCustom;
using godot::IndexSequence;
using godot::BuildIndexSequence;

namespace traits
{


namespace details
{
template <std::size_t i, typename T>
struct TypeAt
{
	using type = T;
};

template <typename Sequence, typename ...Args>
struct TypeListBase;

template <std::size_t N, std::size_t... indices, typename ...Args>
struct TypeListBase<BuildIndexSequence<N, indices...>, Args...> : TypeAt<indices, Args>... 
{
	static_assert(sizeof...(indices) == sizeof...(Args), "size mismatch");
private:
	using Self = TypeListBase<BuildIndexSequence<N, indices...>, Args...>;
	template <std::size_t i, typename T>
	static consteval TypeAt<i, T> get(TypeAt<i, T>);
public:
	template <std::size_t i>
	using type = typename decltype(get<i>(std::declval<Self>()))::type;
};

}
template <typename ...Args>
struct TypeList : details::TypeListBase<BuildIndexSequence<sizeof...(Args)>, Args...> 
{
	static constexpr std::size_t count = sizeof...(Args);
};


template <typename T>
struct MemFunctionTrait;

#define CALICO_MEM_FN_TRAIT(m_cvref_spec) \
template <typename R, typename T, typename ...Args> \
struct MemFunctionTrait<R(T::*)(Args...) m_cvref_spec>\
{\
	using type = R(T::*)(Args...) m_cvref_spec;\
	using arg_list = TypeList<Args...>;\
	using ret = R;\
	using owner = T; \
};
CALICO_MEM_FN_TRAIT(const)
CALICO_MEM_FN_TRAIT()

#undef CALICO_MEM_FN_TRAIT


}

struct CallHelper
{
	template <typename F>
	using owner_t = typename traits::MemFunctionTrait<F>::owner;
	template <typename F>
	static void call(owner_t<F>* obj, F&& mem_fn, const Variant** p_arguments, int p_argcount, Variant& r_return_value, GDExtensionCallError& r_call_error)
	{
		using MemFnInfo = traits::MemFunctionTrait<F>;
		using Ret = typename MemFnInfo::ret;
		using ArgList = typename MemFnInfo::arg_list;
		using T = owner_t<F>;

		if (p_argcount > ArgList::count)
		{
			r_call_error.error = GDEXTENSION_CALL_ERROR_TOO_MANY_ARGUMENTS;
			r_call_error.expected = ArgList::count;
			return;
		}
		if (p_argcount < ArgList::count)
		{
			r_call_error.error = GDEXTENSION_CALL_ERROR_TOO_FEW_ARGUMENTS;
			r_call_error.expected = ArgList::count;
			return;
		}
		static auto invoke_fn = []<std::size_t ...Indices>(T* o, F&& mf, const Variant** args, Variant& ret, GDExtensionCallError& err, IndexSequence<Indices...> Is)
		{
#ifdef DEBUG_ENABLED
			if constexpr (std::is_void_v<Ret>)
			{
				(o->*mf)(godot::VariantCasterAndValidate<typename ArgList::template type<Indices>>::cast(args, Indices, err)...);
			}
			else
			{
				ret = (o->*mf)(godot::VariantCasterAndValidate<typename ArgList::template type<Indices>>::cast(args, Indices, err)...);
			}
#else
			if constexpr (std::is_void_v<Ret>)
			{
				(o->*mf)(godot::VariantCaster<typename ArgList::template type<Indices>>::cast(args, Indices)...);
			}
			else
			{
				ret = (o->*mf)(godot::VariantCaster<typename ArgList::template type<Indices>>::cast(args, Indices)...);
			}
#endif
		};

		invoke_fn(obj, std::forward<F>(mem_fn), p_arguments, r_return_value, r_call_error, BuildIndexSequence<ArgList::count>{});
	}
};


template <typename F>
class LambdaCallable final : public CallableCustom
{
	static_assert(!std::is_member_function_pointer_v<F>, "lambda callable does not support member function pointers");
public:
	LambdaCallable(F&& i_f) : function{ std::move(i_f) } { }
	LambdaCallable(F& i_f) : function{ i_f } { }
	virtual uint32_t hash() const override { return godot::hash_one_uint64((uint64_t)(this)); }
	virtual String get_as_text() const override { return "<LambdaCallable>"; }
	static bool compare_equal_func(const CallableCustom* a, const CallableCustom* b) { return a == b; }
	virtual CompareEqualFunc get_compare_equal_func() const override { return &LambdaCallable::compare_equal_func; }
	static bool compare_less_func(const CallableCustom* a, const CallableCustom* b) 
	{
		constexpr std::less<const void*> lt;
		return lt(a, b);
	}

	virtual CompareLessFunc get_compare_less_func() const override { return &LambdaCallable::compare_less_func; }
	virtual bool is_valid() const override { return true; }
	virtual ObjectID get_object() const override { return ObjectID{}; }
	virtual void call(const Variant** p_arguments, int p_argcount, Variant& r_return_value, GDExtensionCallError& r_call_error) const override
	{
		if constexpr (std::is_pointer_v<F>)
		{
			call_with_variant_args_static_ret(function, p_arguments, p_argcount, r_return_value, r_call_error);
		}
		else
		{
			CallHelper::call(&function, &F::operator(), p_arguments, p_argcount, r_return_value, r_call_error);
		}
	}

private:
	mutable F function;

};

template <typename F>
Callable create_lambda_callable(F&& m)
{
	auto* custom_cb = memnew(LambdaCallable{ std::forward<F>(m) });
	return Callable{ custom_cb };
}
}

#define callable_lambda(m_lambda) ::calico::create_lambda_callable(m_lambda)

#endif // CALICO_LAMBDA_CALLABLE
