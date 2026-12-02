#include "units.h"
// #include <concurrent_unordered_map.h>
#include "types.h"
#include <map>

#define CalculateMetricPrefixV(metric) ((long double)std::metric::num / (long double)std::metric::den)
namespace GL {
	// static std::map<uint16_t, value::si_unit> si_unit_types;
	static GL::epoch_map< value::si_unit, uint16_t> si_unit_types;
	// static concurrency::concurrent_unordered_map<uint16_t, value::si_unit> si_unit_types;
	

	// get the cached si unit for this type
	value::si_unit& value::get_si_unit(uint16_t hash) {
#if 1
		static thread_local fixed_map< uint16_t, value::si_unit*, 4> si_unit_type_cache(+[](uint16_t const& hash) -> value::si_unit* { return &si_unit_types[hash]; });
		return *si_unit_type_cache[hash];
#else
		return si_unit_types[hash];
#endif
	};
	//const concurrency::concurrent_unordered_map<uint16_t, value::si_unit>& 
    const GL::epoch_map< value::si_unit, uint16_t>&
		value::all_known_unit_types() {
		return si_unit_types;
	};

	static GL::epoch_map< GL::any, GL::string>
	// static concurrency::concurrent_unordered_map<GL::string, GL::any> 
		abbreviation_to_type_map;
	const GL::epoch_map< GL::any, GL::string>&
		// concurrency::concurrent_unordered_map<GL::string, GL::any>&
		value::abbreviations_to_type() {
		return abbreviation_to_type_map;
	};

#ifdef DECL_UNIT_LITERALS
#define DerivedUnitType(type, category, abbreviation, Ratio, Translation) \
    static const auto* type ## _pkg{ &GL::value::get_si_unit(value::Categories::##category##::unitType_m[0], value::Categories::##category##::unitType_m[1], value::Categories::##category##::unitType_m[2], value::Categories::##category##::unitType_m[3], value::Categories::##category##::unitType_m[4], value::Categories::##category##::unitType_m[5]).get_impl_unit(Ratio, Translation, #type, #abbreviation) }; \
    static bool type ## _added_to_base { GL::type_of< type >().add_base(GL::type_of<GL::value>()) && GL::type_of< type >().try_update_name( #type ) && abbreviation_to_type_map.insert({#abbreviation, GL::any::instance(GL:: type()) }).second }; \
    value::package type ## ::unique_pkg() { return type ## _pkg->default_bits; };

#define DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, prefix, prefix_abbrev) \
    DerivedUnitType(prefix ## type, category, prefix_abbrev ## abbreviation, ratio * CalculateMetricPrefixV(prefix), Translation)

#define DerivedUnitTypeWithMetricPrefixes(type, category, abbreviation, ratio, Translation) \
	DerivedUnitType(type, category, abbreviation, ratio, Translation); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, femto, f); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, pico, p); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, nano, n); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, micro, u); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, milli, m); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, centi, c); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, deci, d); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, deca, da); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, hecto, h); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, kilo, k); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, mega, M); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, giga, G); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, tera, T); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, peta, P)

	DerivedUnitList; // this loops through the definitions for DerivedUnitTypeWithMetricPrefixes() and DerivedUnitType() for all units. Change thosse macro definitions to change the implimentations. 

#undef DerivedUnitTypeWithMetricPrefixes
#undef DerivedUnitTypeWithMetricPrefix
#undef DerivedUnitType




#endif

};