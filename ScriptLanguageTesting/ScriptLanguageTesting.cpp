#pragma once
//#include <math.h>
//#include <stdio.h>
//#include <algorithm>
//#include <iterator>
//#include <fstream>
//#include <iostream>
//#include <sstream>
//#include <string>
//#include <vector>
//#include <map>
//#include <iostream>
//#include <string>
//#include <string_view>
//#include <regex>
//#include <list>
//#include <thread>
//#include <concurrent_unordered_map.h>
//#include <stdlib.h>
#include "aba_problem.h"
#include "util.h"
#include "Parallel.h"
#include "ParallelTasks.h"
#include "units.h"
#include "Stopwatch.h"
//#include "stopwatch.h"
//#include "strings.h"
//#include "types.h"
#include "scripting.h"
#include "datetime.h"
#include "array_allocator.h"
#include "FunctionWrapper.h"


namespace GL {
    class stopwatch_group {
    protected:
        GL::thread_object_no_default<std::map<long long, long long>>
            time_results;
        GL::string
            name;
        long long
            start;
    public:
        stopwatch_group(GL::string Name = GL::string::empty_string())
            : name(Name)
            , start(clock::ns())
        {};
        ~stopwatch_group() {
            long long end = clock::ns();
            std::map<long long, long double> quantile;
            long double total_count = 0;
            time_results.for_each([&](auto const& times) {
                for (auto& pair : times) {
                    quantile[pair.first] += pair.second;
                    total_count += pair.second;
                }
            });
            if (total_count > 0) {
                long long min = -1;
                long long fst = -1;
                long long mid = -1;
                long long trd = -1;
                long long max = -1;
                long double totalizer = 0.0;
                long long Total = 0;

                for (auto& pair : quantile) {
                    pair.second /= total_count;
                    Total += pair.first;
                    totalizer += pair.second;
                    pair.second = totalizer;

                    if (min == -1) {
                        min = pair.first;
                    }
                    if (fst == -1
                        && pair.second >= 0.25) {
                        fst = pair.first;
                    }
                    if (mid == -1
                        && pair.second >= 0.50) {
                        mid = pair.first;
                    }
                    if (trd == -1
                        && pair.second >= 0.75) {
                        trd = pair.first;
                    }
                    max = pair.first;
                }

                auto out = std::vector{
                    GL::millisecond(GL::nanosecond(static_cast<long double>(min))).to_string(),
                    GL::millisecond(GL::nanosecond(static_cast<long double>(fst))).to_string(),
                    GL::millisecond(GL::nanosecond(static_cast<long double>(mid))).to_string(),
                    GL::millisecond(GL::nanosecond(static_cast<long double>(trd))).to_string(),
                    GL::millisecond(GL::nanosecond(static_cast<long double>(max))).to_string(),
                    GL::millisecond(GL::nanosecond(static_cast<long double>(end - start))).to_string()
                };
                if (name.length() > 0) {
                    std::cout << GL::printf("%.*s: [ Min: %.*s, 25%: %.*s, 50%: %.*s, 75%: %.*s, Max: %.*s ] Over %.*s\n",
                        name.length(), name.c_str().data(),
                        out[0].length(), out[0].c_str().data(),
                        out[1].length(), out[1].c_str().data(),
                        out[2].length(), out[2].c_str().data(),
                        out[3].length(), out[3].c_str().data(),
                        out[4].length(), out[4].c_str().data(),
                        out[5].length(), out[5].c_str().data()
                    );
                }
                else {
                    std::cout << GL::printf("[ Min: %.*s, 25%: %.*s, 50%: %.*s, 75%: %.*s, Max: %.*s ] Over %.*s\n",
                        out[0].length(), out[0].c_str().data(),
                        out[1].length(), out[1].c_str().data(),
                        out[2].length(), out[2].c_str().data(),
                        out[3].length(), out[3].c_str().data(),
                        out[4].length(), out[4].c_str().data(),
                        out[5].length(), out[5].c_str().data()
                    );
                }
            }
        };
        class wrapper {
        private:
            stopwatch_group* P;
            long long startTime;

        public:
            wrapper(stopwatch_group* p) : P{ p }, startTime{ clock::ns() } {};
            wrapper(wrapper const&) = delete;
            wrapper(wrapper&&) = delete;
            wrapper& operator=(wrapper const&) = delete;
            wrapper& operator=(wrapper&&) = delete;
            ~wrapper() {
                startTime -= clock::ns();
                startTime *= -1ll;
                P->time_results->operator[](startTime)++;
            };
            constexpr operator bool() const { return true; };
        };

    public:
        auto debug_timer() {
            return wrapper(this);
        };

    };

    template<typename T, bool use_epoch_protections = true>
    class versioned_wrapper {
    public:
        using allocator = std::conditional_t<use_epoch_protections,
            GL::fast_atomic_epoch_allocator< std::pair<size_t, T> >,
            GL::fast_atomic_allocator< std::pair<size_t, T> >
        >;

    public:
        typename allocator
            alloc;
        GL::atomic_shared_ptr<std::pair<size_t, T>>
            val;
        auto guard_critical_section_impl() {
            if constexpr (use_epoch_protections) {
                return alloc.guard_critical_section();
            }
            else {
                return 0ull;
            }
        }
        typedef decltype(GL::detail::function_signature(&guard_critical_section_impl)) function_header;
        typedef typename function_header::Return_Type guard_critical_section_type;

    public:
        versioned_wrapper(T&& init = {}) : alloc(), val() {
            val.store(alloc.AllocShared(0ull, std::forward<T>(init)));
        };
        versioned_wrapper(versioned_wrapper const&) = delete;
        versioned_wrapper(versioned_wrapper&&) = delete;
        versioned_wrapper& operator=(versioned_wrapper const&) = delete;
        versioned_wrapper& operator=(versioned_wrapper&&) = delete;
        ~versioned_wrapper() = default;
        // inserts the newest input value only if the cache_version is greater than the previous value. 
        bool store(size_t cache_version, T const& input) {
            if (auto protected_copy = val.load_fast()) {
                if (protected_copy->first < cache_version) {
                    auto guard{ guard_critical_section_impl() };
                    auto new_v = alloc.AllocShared(cache_version, input);
                    while (true) {
                        if (protected_copy = val.load_fast()) {
                            if (protected_copy->first < cache_version) {
                                if (val.compare_exchange(protected_copy.get(), std::move(new_v))) {
                                    return true;
                                }
                            }
                            else {
                                // do nothing
                                return false;
                            }
                        }
                    }
                }
            }
            return false;
        };
        // inserts the newest input value only if the cache_version is greater than the previous value. Will call the provided function to spawn the input value in that case.
        template <typename F> bool store_f(size_t cache_version, F const& functional_input) {
            if (auto protected_copy = val.load_fast()) {
                if (protected_copy->first < cache_version) {
                    auto guard{ guard_critical_section_impl() };
                    auto new_v = alloc.AllocShared(cache_version, functional_input());
                    while (true) {
                        if (protected_copy = val.load_fast()) {
                            if (protected_copy->first < cache_version) {
                                if (val.compare_exchange(protected_copy.get(), std::move(new_v))) {
                                    return true;
                                }
                            }
                            else {
                                // do nothing
                                return false;
                            }
                        }
                    }
                }
            }
            return false;
        };
        GL::shared_ptr<std::pair<size_t, T>> load() {
            return val.load();
        };
        GL::fast_shared_ptr<std::pair<size_t, T>> load_fast() {
            return val.load_fast();
        };
        template <typename U = T> guard_critical_section_type guard_critical_section() {
            if constexpr (use_epoch_protections) {
                return alloc.guard_critical_section();
            }
            else {
                static_assert(false, "Epoch functions are unavailable with the provided template parameters");
                return 0ull;
            }
        };
        template <typename U = T> T& ref() {
            if constexpr (use_epoch_protections) {
                return val.load_fast()->second;
            }
            else {
                static_assert(false, "Ref functions are unavailable with the provided template parameters");
                return *((T*)nullptr);
            }
        }
    };


};

#include "../GpuProgramming/matrix.h"
namespace GL {
    template<typename T>
    class gpu_matrix {
        template<typename U> friend class gpu_matrix;

    protected:
        static constexpr bool is_unit = std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>;
        static decltype(auto) predetermine_inner_type() {
            if constexpr (std::is_arithmetic_v<T>) {
                if constexpr (std::is_floating_point_v<T>) {
                    return static_cast<float*>(nullptr);
                }
                else if constexpr (std::is_unsigned_v<T>) {
                    if constexpr (sizeof(T) >= sizeof(unsigned long)) return static_cast<unsigned long*>(nullptr);
                    else if constexpr (sizeof(T) >= sizeof(unsigned int)) return static_cast<unsigned int*>(nullptr);
                    else return static_cast<unsigned char*>(nullptr);
                }
                else {
                    if constexpr (sizeof(T) >= sizeof(long)) return static_cast<long*>(nullptr);
                    else if constexpr (sizeof(T) >= sizeof(int)) return static_cast<int*>(nullptr);
                    else return static_cast<char*>(nullptr);
                }
            }
            else if constexpr (is_unit) {
                return static_cast<float*>(nullptr);
            }
            else {
                static_assert(false, "Did not recognize the requested matrix type");
            }
        };
        using storage_t = std::remove_pointer_t<typename GL::parallel::impl::function_traits<decltype(std::function(&predetermine_inner_type))>::result_type>;
        using mat_t = GL::GPU::matrix<storage_t>;
        GL::parallel::single_threaded::Task<mat_t> current_task;

    public:
        struct dimensions {
            unsigned int X;
            unsigned int Y;
            unsigned int Z;
        };

        // normal constructor
        //explicit gpu_matrix(dimensions d) {
        //    current_task = GL::parallel::single_threaded::async([](dimensions const& d) -> mat_t {
        //        return mat_t(GL::GPU::dimensions{ d.X, d.Y, d.Z });
        //    }, d);
        //};
        //// normal constructor
        explicit gpu_matrix(unsigned int X, unsigned int Y = 1, unsigned int Z = 1) {
            current_task = GL::parallel::single_threaded::async([](dimensions const& d) -> mat_t {
                 return mat_t(GL::GPU::dimensions{ d.X, d.Y, d.Z });
            }, dimensions{ X,Y,Z });
        };
        // empty constructor
        gpu_matrix() 
            : current_task(GL::parallel::single_threaded::async([]() -> mat_t {
                 return mat_t();
            })) 
        {};
        // weak copy of another matrix. Shares a reference to the same, underlying matrix.        
        gpu_matrix(gpu_matrix const& rhs) 
            : current_task(rhs.current_task) 
        {};
        gpu_matrix& operator=(gpu_matrix const& rhs) {
            current_task = rhs.current_task;
        };
        ~gpu_matrix() = default;

        template <typename U>
        gpu_matrix<T>& operator+=(gpu_matrix<U> const& rhs) {
            if constexpr (std::is_same_v<T, U>) {
                current_task = current_task.and_then(rhs.current_task, [](GL::any const& LHS, GL::any const& RHS) -> GL::any {
                    LHS.cast<mat_t>() += RHS.cast<gpu_matrix<U>::mat_t>();
                    return LHS;
                });
            }
            else if constexpr (is_unit && gpu_matrix<U>::is_unit) {
                GL::value::confirm_unary_arithmetic_constexpr<T, U>();
                current_task = current_task.and_then(rhs.current_task, [](GL::any const& LHS, GL::any const& RHS) -> GL::any {
                    if constexpr (GL::value::is_scalar_constexpr<T>()) {
                        LHS.cast<mat_t>() += RHS.cast<gpu_matrix<U>::mat_t>();
                    }
                    else if constexpr (GL::value::is_scalar_constexpr<U>()) {
                        LHS.cast<mat_t>() += RHS.cast<gpu_matrix<U>::mat_t>();
                    }
                    else if constexpr (GL::value::identical_units_constexpr<U, T>()) {
                        LHS.cast<mat_t>() += RHS.cast<gpu_matrix<U>::mat_t>();
                    }
                    else if constexpr (GL::value::same_si_units_constexpr<U, T>()) {
                        constexpr double premult = (double)(U::conversion_ratio * T::inverted_conversion_ratio);
                        constexpr double premad = (double)((U::conversion_translation * (U::conversion_ratio * T::inverted_conversion_ratio)) - T::conversion_translation);
                        if constexpr (premad == 0.0) {
                            if constexpr (premult == 1.0) LHS.cast<mat_t>() += RHS.cast<gpu_matrix<U>::mat_t>();                            
                            else LHS.cast<mat_t>() += (RHS.cast<gpu_matrix<U>::mat_t>() * (storage_t)premult);
                        }
                        else {
                            if constexpr (premult == 1.0) LHS.cast<mat_t>() += (RHS.cast<gpu_matrix<U>::mat_t>() + (storage_t)premad);
                            else LHS.cast<mat_t>() += ((RHS.cast<gpu_matrix<U>::mat_t>() * (storage_t)premult) + (storage_t)premad);
                        }
                    }
                    else {
                        static_assert(false, "Normal arithmetic failed due to incompatible non-scalar value");
                    }
                    return LHS;
                });
            }
            else {
                current_task = current_task.and_then(rhs.current_task, [](GL::any const& LHS, GL::any const& RHS) -> GL::any {
                    LHS.cast<mat_t>() += RHS.cast<gpu_matrix<U>::mat_t>().cast<storage_t>();
                    return LHS;
                });
            }
            return *this;
        };

        //gpu_matrix& operator=(T rhs);
        gpu_matrix& operator+=(T rhs) {
            current_task = current_task.then([](GL::any const& LHS, T const& RHS) -> GL::any {
                LHS.cast<mat_t>() += (storage_t)RHS;                
                return LHS;
            }, rhs);
            return *this;
        };
        //gpu_matrix& operator-=(T rhs);
        //gpu_matrix& operator*=(T rhs);
        //gpu_matrix& operator/=(T rhs);

        T operator[](unsigned int n) const {
            return current_task.then([](mat_t const& LHS, unsigned int RHS) -> T {
                storage_t out = LHS[RHS];
                return (T)out;
            }, n).get();
        };



    };
};





using namespace GL::literals;
//static constexpr auto a1 = GL::value::si_unit::calc_si_hash(2, 1, -3, -2, 0, 0);
//static constexpr auto a2 = GL::value::si_unit::calc_si_hash(-2, -1, 3, 2, 0, 0);

static_assert(9_ac < (9.55_ac).round(10.5f).min(10_ac).max(1.0_ac), "Required for units to work in a constexpr fashion");
static_assert((50_ft).mod(9_ft) == GL::scalar(50 % 9), "Required for units to work in a constexpr fashion");
static_assert((50_ft % 9_ft) == GL::scalar(50 % 9), "Required for units to work in a constexpr fashion");
static_assert(GL::mile(GL::constants::c() * 1_yr) == GL::millimeter(GL::constants::c() * 1_yr), "Required for units to work in a constexpr fashion");
static_assert(1_slug_per_cu_ft * GL::cubic_foot(1_IMGH * 1_hr) == 1_slug_per_cu_ft * (1_IMGH * -1_hr).abs(), "Required for units to work in a constexpr fashion");

static constexpr GL::scalar zero = GL::constants::pi().sin_fast();
static constexpr GL::scalar one = (GL::constants::pi() * 2.0_n).cos_fast();
static constexpr GL::scalar six_point_three_one_three = (GL::constants::pi() * 0.55_n).tan_fast();
static constexpr GL::scalar zero_point_zero_eight_seven = (5_deg).sin_fast();

static constexpr GL::kilowatt energy_generation_potential(GL::gallon_per_minute const& flowrate, GL::foot const& headloss) {
    constexpr auto sub_mult = GL::constants::d() * (100.0_n / 131.0_n) * GL::constants::g();
    return flowrate * sub_mult * headloss;
};
static constexpr GL::square_foot SurfaceAreaCircle(GL::foot Diameter) {
    return Diameter * Diameter * GL::constants::pi_n() * 0.25_n;
};
static constexpr GL::gallon VolumeCylinder(GL::foot Diameter_feet, GL::foot Height_feet) {
    return SurfaceAreaCircle(Diameter_feet) * Height_feet;
};
static constexpr GL::feet_per_hour Cylinder_FlowRate_to_LevelRate(GL::gallon_per_minute FlowRate, GL::foot Diameter) {
    return GL::cubic_foot_per_hour(FlowRate) / SurfaceAreaCircle(Diameter);
};
static constexpr GL::foot Cylinder_Volume_to_Level(GL::cubic_foot volume, GL::foot Diameter) {
    return volume / SurfaceAreaCircle(Diameter);
};
static constexpr GL::pounds_per_square_inch Head_to_Pressure(GL::foot HydraulicHead, GL::foot BaseElevation) {
    return (GL::head)(float)(HydraulicHead - BaseElevation);
};
static GL::inch EquivalentPipeDiameter_ConstantFlow(GL::foot pipe1_length, GL::foot pipe2_length, GL::inch pipe1_diameter, GL::inch pipe2_diameter) {
    // from: https://pdf.sciencedirectassets.com/278653/1-s2.0-S1877705817X00179/1-s2.0-S1877705817313991/main.pdf?X-Amz-Security-Token=IQoJb3JpZ2luX2VjEPD%2F%2F%2F%2F%2F%2F%2F%2F%2F%2FwEaCXVzLWVhc3QtMSJGMEQCIBvCRSY0I3te7nlj1iryyTb7MJTMPlVrOssmSDmmxV56AiAOJzRyuDwv%2BcxvCkzzBTbcYVnOlp9QuUNZXTAJtEbR9iq9AwjJ%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F8BEAMaDDA1OTAwMzU0Njg2NSIMFIToVymz2aRmF6wtKpEDd85poqyoqiweTRIQd8GtOo8E9%2B%2BWPFX4UGDtF%2BCf3CvpqKTvXU0urOQZ65lYpDzzBYxIKwU2PaQCY7m0iy1blMFKDOS7GfGqB2RcmXVnl2yXpzI%2FbFs2DM8jVvjkwSIJxf3aNcQQJJ5zKMbU3phJkvg55wxYdXAx5FpH6jOfJO02Uq98AE6S0cWS2mIgLlJ%2BGCpDfPXhadC1ZD8BuWQb8Eva26Ps68HXE30%2BXlVnWfhMqvccsYQtWB6Ch7K9wQ3LYrE7Xwts67%2B%2B42zO%2BZ419T0%2FDW7cRUTqGCe17Ur1EaAYCUmXXTZNNGmX7g7hOvms6eDeO%2F8WkllFbotUW0voTLq%2FERQsfZpDVXLSTuOY%2FqOGlIiqvM3VQ6XVpX3K4WxthnRzKQuhsuKn6eU0rhbSsUsrUNximKHemJV5Ve4h%2FChM8q3BvQWMHN2A84EAKzPJ2ukkwuAHYD6PrtwDPiFQqY1m1T43%2BHlc2PSgxWtjm1jnUGpw1wMh0oMYpT369NPfk8unN3QLIij8ZMCtpAVObjww2s2tgAY67AE7DyXRJTBae%2F92UFkxxo7R8PPoP0RsSrYHHpp5zxYei0NOlWNgvZN%2FK%2FTfxzBycZuSvkLmhNm7FIp4c8Khddt3YSbmk1%2BN01vlAI7TymZmGn%2Ff%2Fq8tUyW6hJsdjivJXCW%2BGDeJ8msALEthedb3a0L7Ziic%2Bb6YrmbmvbusHF0LutJ6EWiMa%2B48RK5NkdehNzqWj9MmmkfmTk93RYP80Ll4R6srvlhixx%2Bl9KHxCJPZz8vSki0LFu86P0QwfPfYdcqHyWS0dDkgs2j3CQeCHBtxwtv3y3C8qC4gDEILsS2iPGECN3jFtL4GSWkIFA%3D%3D&X-Amz-Algorithm=AWS4-HMAC-SHA256&X-Amz-Date=20210123T014359Z&X-Amz-SignedHeaders=host&X-Amz-Expires=300&X-Amz-Credential=ASIAQ3PHCVTYSWFXPUFL%2F20210123%2Fus-east-1%2Fs3%2Faws4_request&X-Amz-Signature=ebf9629e15e043d99b422b093bfef1cc1af095fe76298a81bc4ce33b8c812e2a&hash=16c0bc952b2da6894978af4488940ed24c84691d41e1de87abd2012b16027cfa&host=68042c943591013ac2b2430a89b270f6af2c76d8dfd086a07176afe7c76c2c61&pii=S1877705817313991&tid=spdf-24b18965-1fee-4f69-bcb5-d2f705f42550&sid=6e4529fc8bf8934ce51b64a3dcc0320f0b1dgxrqa&type=client
    return GL::inch(::pow((float)(pipe1_length + pipe2_length), 0.2f) / ::pow((((float)pipe1_length / ::pow((float)pipe1_diameter, 5.0f)) + ((float)pipe2_length / ::pow((float)pipe2_diameter, 5.0f))), 0.2));
};
static GL::scalar EquivalentPipeRoughness(GL::inch desiredDiameter, GL::foot pipe1_length, GL::foot pipe2_length, GL::inch pipe1_diameter, GL::inch pipe2_diameter, GL::scalar pipe1_roughness, GL::scalar pipe2_roughness) {
    // From: https://ecommons.udayton.edu/cgi/viewcontent.cgi?article=1013&context=cee_fac_pub
    // Eq. 3.4

    auto L_r = pipe1_length + pipe2_length;
    auto D_r = desiredDiameter; // cweeMath::Faverage({ pipe1_diameter, pipe2_diameter });

    if (pipe1_diameter == pipe2_diameter && pipe1_roughness == pipe2_roughness) return pipe1_roughness;

    double C_r =
        ::pow((float)L_r / (::pow((float)D_r, 4.87f)), 0.54f)
        *
        ::pow(((float)pipe1_length / ((::pow((float)pipe1_diameter, 4.87f)) * (::pow((float)pipe1_roughness, 1.85)))) + ((float)pipe2_length / ((::pow((float)pipe2_diameter, 4.87f)) * (::pow((float)pipe2_roughness, 1.85f)))), -0.54f);

    return C_r;
};

static constexpr GL::kilowatt xyzwabc4 = energy_generation_potential(1000_gpm, 200_ft);
static constexpr GL::pounds_per_square_inch xyzwabc5 = Head_to_Pressure(498.86_ft, 400_ft);

/* Approximation based on regression. Source: www.ewra.net/ew/pdf/EW_2017_58_74.pdf : Note that this formula is not reliable, and quickly does not align with expectations. */
static constexpr GL::scalar PipeRoughnessConversion_HW_to_DW(GL::scalar HW_roughness) {
    return (1.5_n).min((0.028_n).max(
        (-0.0000028183185026_n * HW_roughness.constexpr_pow(4_exp))
        + (0.0014243470892602_n * HW_roughness.constexpr_pow(3_exp))
        + (-0.267451030006944_n * HW_roughness.constexpr_pow(2_exp))
        + (22.072188172073_n * HW_roughness)
        + (-673.672526526534_n)
    ));
};
/* Approximation based on regression. Source: www.ewra.net/ew/pdf/EW_2017_58_74.pdf : Note that this formula is not reliable, and quickly does not align with expectations. */
static constexpr GL::scalar PipeRoughnessConversion_DW_to_HW(GL::scalar DW_roughness) {
    return (170_n).min((50_n).max(
        (-28.845364406152_n * DW_roughness.constexpr_pow(4_exp))
        + (34.250225016229_n * DW_roughness.constexpr_pow(3_exp))
        + (-62.591795817284_n * DW_roughness.constexpr_pow(2_exp))
        + (103.276842824486_n * DW_roughness)
        + (-149.373579659483_n)
    ));
};

static constexpr auto HW_roughness = 70_n;
static constexpr auto DW_roughness = PipeRoughnessConversion_HW_to_DW(HW_roughness);
static constexpr auto HW_roughness2 = PipeRoughnessConversion_DW_to_HW(DW_roughness);

static constexpr auto dbl_0 = 501.1515151515;
static constexpr auto uint_0 = GL::cmath::constexpr_double_to_uint64(dbl_0);
static constexpr auto dbl1 = GL::cmath::constexpr_uint64_to_double(uint_0);
static constexpr auto uint_1 = GL::cmath::constexpr_double_to_uint64(dbl1);
static constexpr auto dbl2 = GL::cmath::constexpr_uint64_to_double(uint_1);

static constexpr auto abc12 = 100_gpm * 10_gal;
static constexpr auto abc12b = decltype(abc12)(100.0f) / 10_gal;
namespace GL {
    using square_foot_per_second = decltype(10_sq_ft / 1_s);
    using square_ft_per_cfs = decltype(10_sq_ft / 1_cfs);
    using cfs_per_ft = decltype(1_cfs / 1_ft);
    using square_cfs_per_ft = decltype(cfs_per_ft(1.0) * cfs_per_ft(1.0));
    using ft_per_cfs = decltype(1_ft / 1_cfs);    
    using kg_per_cu_m = decltype(1_kg / 1_cu_m);
};
static constexpr auto Testing = GL::cubic_foot_per_second(GL::cfs_per_ft(1.0f) * GL::meter(1_ft));
static constexpr GL::newton DragForce = 0.5_n * (1.225_kg_per_cu_m * 30_mps) * (30_mps * 0.24_n * 2.3_sq_m);
static constexpr GL::watt PowerWatts = DragForce * 30_mps;
static constexpr auto tempTest = 1_ac * 1_ft;
static constexpr GL::cubic_foot_per_second Q_STAGNANT = 0.005_gpm;     // 0.005 gpm = 1.114e-5 cfs

static constexpr GL::square_foot constexpr_pow_example = (10_sq_ft / GL::meter(1_ft)).constexpr_pow(2_exp);
static constexpr GL::square_foot constexpr_pow_example2 = (10_m).constexpr_pow(2_exp);                                                                                                                                                  
static constexpr GL::foot constexpr_pow_example3 = (100_sq_ft).constexpr_pow(GL::literals::exponent_t<GL::cmath::constexpr_double_to_uint64(0.5)>{});
static constexpr GL::second constexpr_pow_example4 = (10_Hz).constexpr_pow(-1_exp);
static constexpr GL::meter constexpr_pow_example5 = (1.0_n / (10_m * 10_m)).constexpr_pow(-0.5_exp);
static constexpr GL::hertz constexpr_pow_example6 = (10_Hz * 10_Hz).constexpr_pow(0.5_exp);
static constexpr GL::hertz constexpr_pow_example7 = ((10_Hz * 10_Hz) / 1.0_n).constexpr_pow(0.5_exp);

static constexpr GL::scalar unitScalar = 1;
static constexpr GL::scalar dis = 0.04 / 12.0; // discount rate
static constexpr GL::scalar g = 0.025 / 12.0; //growth rate
static constexpr GL::scalar inflation = 0.025 / 12.0;
static constexpr GL::scalar leak_reduction_eta = 0; // 0 ONLY WE ASSUME ALL LEAKS FIXED AT TIME 0 SO NO LEAKAGE REMAINING
static constexpr GL::scalar do_nothing_eta = 1.0; // set to 1 to include the benefits of the initial survey and repair over the study period
static constexpr GL::scalar w_prv = 0.025 / 12.0;
// static constexpr scalar_t N_PRV = 20.0;
static constexpr GL::scalar w_pat = 0.025 / 12;
// static constexpr scalar_t N_PAT = 20.0;
static constexpr GL::scalar w_E = 0.025 / 12;
static constexpr decltype(1_n / 1_kWh) Ce = 0.12; // $ / KWh
static constexpr decltype(1_n / 1_gal) Cvp = 682.6732941_n / 1_ac_ft; // 0.001215862; // $ / gallon
static constexpr decltype(1_MG / 1_mnth) connectionLeakRate = 4_gpd;
static constexpr decltype((1_MG / 1_mnth) / 1_mi) SystemLeakRatePerMile = connectionLeakRate * ((92950900.0 / 4.0) / 365.0) / 852.95_mi;
static constexpr GL::scalar PercRigid = 0.75;
static constexpr GL::scalar w_F = 0.025 / 12.0;
static constexpr GL::scalar w_M = 0.025 / 12.0;
static constexpr GL::scalar w_su = 0.025 / 12.0;
static constexpr decltype(1_MG / 1_mnth)  L = 500000.00_gal / 1_yr; // flowrate per leak average(gal / year) / months per year = gal / month
static constexpr GL::scalar	Calr = 5340.7; // cost per leak to repair
static constexpr GL::scalar Dldr = 1; // true positive rate for leak detection, cannot find for Marin in Amanda's data
template <int months, typename T> static constexpr T Get_F_Given_P(T input, GL::scalar rate) {
    return input* (rate + 1.0_n).constexpr_pow(GL::literals::exponent_t<GL::cmath::constexpr_double_to_uint64(months)>{});
};
static constexpr decltype(1_n / 1_mi) M = Get_F_Given_P<1 * 12, decltype(1_n / 1_mi)>(605_n / 1_mi, w_M);
static constexpr GL::scalar F = Get_F_Given_P<1 * 12, GL::scalar>(Calr / Dldr, w_F); // adjust for one year, 2022 publication
static constexpr GL::scalar ICF = 1.3_n; // # infrastructure condition factor
static constexpr GL::scalar ILI = 1.1_n; // # infrastructure leakage index
static constexpr GL::scalar N1 = 1.5_n - (1.0_n - (2.0_n / 3.0_n) * (ICF / ILI)) * PercRigid;
static constexpr decltype(SystemLeakRatePerMile) LeakRatePerMile = connectionLeakRate * ((92950900.0_n / 4.0_n) / 365.0_n) / 852.95_mi;
static constexpr auto PowExample = (100_psi).constexpr_pow(GL::literals::exponent_t<GL::cmath::constexpr_double_to_uint64((double)(float)N1)>{}).round(5);
static constexpr GL::cfs_per_ft ConversionExample = (GL::cfs_per_ft(100) * GL::cfs_per_ft(1.0) - GL::square_cfs_per_ft(1.0)).constexpr_pow(0.5_exp);

static constexpr GL::joule example123 = 2_kg * 4_JpkgC * (80_degC - 20_degC);

static constexpr auto fluid_dynamic_viscosity = 0.001_Pa * 1_s;
static constexpr GL::meter fluid_channel_height = 1_cm;
static constexpr auto fluid_pressure_gradient = -4_Pa / 1_m;
constexpr auto fluid_velocity(GL::meter y) {
    return (1.0_n / (2.0_n * fluid_dynamic_viscosity)) * (fluid_pressure_gradient) * (y.constexpr_pow(2_exp) - (fluid_channel_height * y));
};
static constexpr auto fluid_velocity_h = fluid_velocity(fluid_channel_height / 2_n);

static constexpr GL::head 
     pitot_pressure = 14_psi;
static constexpr GL::head
     static_pressure = 60_psi;
static constexpr GL::head
     residual_pressure = 54_psi;
static constexpr GL::gallon_per_minute 
     fire_flow_rating = GL::gallon_per_minute((float)(29.83_n * 0.95_n * GL::inch(2.5_in).constexpr_pow(2_exp) * GL::pounds_per_square_inch(pitot_pressure).constexpr_pow(0.5_exp))) * GL::pounds_per_square_inch(static_pressure - 20_psi).constexpr_pow(0.54_exp) / GL::pounds_per_square_inch(static_pressure - residual_pressure).constexpr_pow(0.54_exp);
static constexpr GL::gallon_per_minute
     fire_flow_rating_2 = [](GL::head PitotPressure, GL::head StaticPressure, GL::head ResidualPressure) constexpr -> GL::gallon_per_minute {
          return GL::gallon_per_minute((float)(29.83_n * 0.95_n * GL::inch(2.5_in).constexpr_pow(2_exp) * GL::pounds_per_square_inch(PitotPressure).constexpr_pow(0.5_exp))) * GL::pounds_per_square_inch(StaticPressure - 20_psi).constexpr_pow(0.54_exp) / GL::pounds_per_square_inch(StaticPressure - ResidualPressure).constexpr_pow(0.54_exp);
     }(pitot_pressure, static_pressure, residual_pressure);


int main() {
    // pre-warm the thread
    if (1) {
#if 0
        while (false) {
            GL::matx<float> lhs(GL::GPU::dimensions{ 100, 100, 1 }); // async
            GL::matx<float> rhs(GL::GPU::dimensions{ 100, 100, 1 }); // async
            lhs = 5; // async
            rhs = 6; // async
            lhs *= rhs; // async
            lhs += rhs; // async
            std::cout << lhs[0].get() << std::endl; // spin waits

            //auto LHS_async = GL::parallel::single_threaded::async([](float value, unsigned int lenX, unsigned int lenY) {
            //    return GL::GPU::matrix<float>::constant(value, lenX, lenY);
            //}, 5, 100, 100);
            //auto RHS_async = GL::parallel::single_threaded::async([](float value, unsigned int lenX, unsigned int lenY) {
            //    return GL::GPU::matrix<float>::constant(value, lenX, lenY);
            //}, 6, 100, 100);
            //LHS_async.then([](GL::GPU::matrix<float>& lhs, GL::GPU::matrix<float>& rhs) {
            //    return lhs * rhs;
            //}, RHS_async.get_any()).then([](GL::GPU::matrix<float>& mult, GL::GPU::matrix<float>& add) {
            //    return mult + add;
            //}, LHS_async.get_any()).then([](GL::GPU::matrix<float>& matrix){
            //    if (auto read = matrix.read()) {
            //        std::cout << read[0] << std::endl;
            //    }
            //}).wait();
            
            //GL::parallel::single_threaded::both(GL::parallel::single_threaded::both(LHS_async, RHS_async).then([](std::pair<GL::any, GL::any> const& job) {
            //    return job.first.cast<GL::GPU::matrix<float>>() * job.second.cast<GL::GPU::matrix<float>>();
            //}), LHS_async).then([](std::pair<GL::any, GL::any> const& job) {
            //    return job.first.cast<GL::GPU::matrix<float>>() + job.second.cast<GL::GPU::matrix<float>>();
            //}).then([](GL::any mad) {
            //    auto& matrix = mad.cast<GL::GPU::matrix<float>>();
            //    if (auto read = matrix.read()) {
            //        std::cout << read[0] << std::endl;
            //    }
            //}).wait();
        }
#endif
        GL::joule example123_runtime = GL::value(2_kg) * GL::value(4_JpkgC) * (GL::value(80_degC) - GL::value(20_degC));
        std::cout << example123 << std::endl;
        std::cout << example123_runtime << std::endl;

        ::Sleep(1000);

        for (GL::foot L = 999_ft; L > 1_ft; L -= 1_ft) {
            auto eq_diam = EquivalentPipeDiameter_ConstantFlow(L, 1000_ft - L, 8_in, 12_in);
            std::cout << eq_diam << std::endl;
            std::cout << EquivalentPipeRoughness(eq_diam, L, 1000_ft - L, 8_in, 12_in, 140, 70) << std::endl;
            std::cout << std::endl;
        }

        std::cout << "\n";
        if (auto LHS = GL::any::instance(0_ft); GL::parallel::async(0, 1'000, [](size_t i, GL::any const& lhs) -> GL::any {
            ++lhs.cast<GL::foot>();
            return lhs;
        }, LHS).get().cast<GL::foot>() != 1'000_ft) std::cout << GL::printf("MATH AINT MATHIN #%i\n", (int)__LINE__);


        if (1) {
            GL::gpu_matrix<float> mat1(100u, 100u, 1u);
            mat1 += 1.0f;
            GL::gpu_matrix<float> mat2(100u, 100u, 1u);
            mat2 += 5.0f;
            mat1 += mat2;
            if (mat1[0] != 6.0f) {
                std::cout << GL::printf("MATH AINT MATHIN #%i\n", (int)__LINE__);
            };
        }
        if (1) {
            GL::gpu_matrix<float> mat1(100u, 100u, 1u);
            mat1 += 1.0f;
            GL::gpu_matrix<int> mat2(100u, 100u, 1u);
            mat2 += 5;
            mat1 += mat2;
            if (mat1[0] != 6.0f) {
                std::cout << GL::printf("MATH AINT MATHIN #%i\n", (int)__LINE__);
            };
        }
        if (1) {
            GL::gpu_matrix<GL::foot> mat1(100u, 100u, 1u);
            mat1 += 1.0_ft;
            GL::gpu_matrix<GL::foot> mat2(100u, 100u, 1u);
            mat2 += 5.0_ft;
            mat1 += mat2;
            if (mat1[0] != 6.0_ft) {
                std::cout << GL::printf("MATH AINT MATHIN #%i\n", (int)__LINE__);
            };
        }
        if (1) {
            GL::gpu_matrix<GL::foot> mat1(100u, 100u, 1u);
            mat1 += 1.0_ft;
            GL::gpu_matrix<GL::meter> mat2(100u, 100u, 1u);
            mat2 += GL::meter(5.0_ft);
            mat1 += mat2;
            if (mat1[0] != 6.0_ft) {
                std::cout << mat1[0] << std::endl;
                std::cout << GL::printf("MATH AINT MATHIN #%i\n", (int)__LINE__);
            };
        }
        if (1) {
            GL::gpu_matrix<GL::foot> mat1(100u, 100u, 1u);
            mat1 += 100.0_ft;
            GL::gpu_matrix<GL::meter> mat2(100u, 100u, 1u);
            mat2 += GL::meter(100.0_ft);
            mat1 += mat2;
            if (mat1[0] != 200.0_ft) {
                std::cout << mat1[0] << std::endl;
                std::cout << GL::printf("MATH AINT MATHIN #%i\n", (int)__LINE__);
            };
        }









        using namespace GL::literals;
        std::cout << 10_n << std::endl;        
        std::cout << 10_ft * 10.0l << std::endl;
        std::cout << 10_ft * 10ull << std::endl;
        std::cout << 10_ft * 10 << std::endl;
        std::cout << 10_ft * 10.0_n << std::endl;
        std::cout << 10_n * 10.0_ft << std::endl;
        std::cout << 10_ft << std::endl;
        std::cout << 10.05_ac << std::endl;
        std::cout << 10_ac + 0.05_ac << std::endl;
        std::cout << 10_ac + 1'000'000_sq_in << std::endl;
        std::cout << 10.0_ac * 10.0_ft << std::endl;
        std::cout << 20_ac * 10_ft << std::endl;
        std::cout << GL::mile(1.0_sq_mi / GL::foot(1_mi)) << std::endl;
        std::cout << 100.0_sq_ft / 10_ft << std::endl;

        std::cout << GL::value(100.0_sq_ft) / 10_in << std::endl;
        std::cout << 100.0_sq_ft / 10_in << std::endl;
        std::cout << GL::value(100.0_sq_ft / 10_in) << std::endl;
        std::cout << GL::value(100.0_sq_ft) / 10_in << std::endl;

        std::cout << GL::value(100.0_W) * 1_hr << std::endl;
        std::cout << 100.0_W * 1_hr << std::endl;
        std::cout << GL::value(100.0_W * 1_hr) << std::endl;
        std::cout << GL::value(100.0_W) * 1_hr << std::endl;

        std::cout << GL::value(100.0_J) * 1_hr << std::endl;
        std::cout << 100.0_J * 1_hr << std::endl;
        std::cout << GL::value(100.0_J * 1_hr) << std::endl;
        std::cout << GL::value(100.0_J) * 1_hr << std::endl;

        std::cout << (GL::fahrenheit(100_degC) + 100_degC).abbreviation() << std::endl;
        std::cout << GL::fahrenheit(100_degC) + 100_degC << std::endl;
        std::cout << GL::value(GL::fahrenheit(100_degC)) << std::endl;

        std::cout << GL::foot(10).constexpr_pow(3_exp) << std::endl;
        std::cout << GL::foot(10).constexpr_pow(3.5_exp) << std::endl;
        std::cout << GL::value(GL::foot(10)).pow(3.0) << std::endl;
        std::cout << GL::value(GL::foot(10)).pow(3.5) << std::endl;
        std::cout << GL::value(GL::foot(10)).pow(3.0_n) << std::endl;
        std::cout << GL::value(GL::foot(10)).pow(3.5_n) << std::endl;

        // 0.174483 / 0.033554 
        if (1){
            auto LHS = GL::any::instance(10_ft);
            auto RHS = GL::any::instance(20_ac);        
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 1'000'000'000, [](size_t i, GL::foot const& LHS, GL::acre const& RHS) -> GL::acre_foot {
                switch (i % 3) {
                case 1:   return GL::value(LHS) * RHS;
                case 2:   return GL::value(LHS) * GL::value(RHS);
                default:  return LHS * RHS;
                }
            }, LHS, RHS).and_then(job1, [](GL::acre_foot const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
                if (result != 200_ac_ft) std::cout << "MATH AINT MATHIN #2\n";
            }).wait();
        }
        // 0.107374 / 0.033554
        if (1){
            auto LHS = GL::any::instance(10_ft);
            auto RHS = GL::any::instance(20_ac);        
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 1'000'000'000, [](size_t i, GL::foot const& LHS, GL::acre const& RHS) -> GL::acre_foot {
                switch (i % 3) {
                case 1:   return GL::inch(LHS) * RHS;
                case 2:   return GL::inch(LHS) * GL::square_foot(RHS);
                default:  return LHS * RHS;
                }
            }, LHS, RHS).and_then(job1, [](GL::acre_foot const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
                if (result != 200_ac_ft) std::cout << "MATH AINT MATHIN #2\n";
            }).wait();
        }
        // 0.053687 / 0.033554
        if (1){
            auto LHS = GL::any::instance(10_m);
            auto RHS = GL::any::instance(20_sq_m);        
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 1'000'000'000, [](size_t i, GL::meter const& LHS, GL::square_meter const& RHS) -> GL::cubic_meter {
                switch (i % 3) {
                case 1:   return GL::meter(LHS) * RHS;
                case 2:   return GL::meter(LHS) * GL::square_meter(RHS);
                default:  return LHS * RHS;
                }
            }, LHS, RHS).and_then(job1, [](GL::cubic_meter const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
                if (result != 200_cu_m) std::cout << "MATH AINT MATHIN #3\n";
            }).wait();
        }
        // 0.033554 / 0.033554
        if (1){
            auto LHS = GL::any::instance(10.0);
            auto RHS = GL::any::instance(20.0);        
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 1'000'000'000, [](size_t i, double const& LHS, double const& RHS) -> double {
                switch (i % 3) {
                case 1:   return (double)(float(LHS) * RHS);
                case 2:   return (double)(LHS * RHS);
                default:  return LHS * RHS;
                }
            }, LHS, RHS).and_then(job1, [](double const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
                if (result != 200.0) std::cout << "MATH AINT MATHIN #4\n";
            }).wait();
        }        
        // 0.046976 / 0.033554
        if (1){
            auto LHS = GL::any::instance(10_m);
            auto RHS = GL::any::instance(20_sq_m);        
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 1'000'000'000, [](size_t i, GL::meter const& LHS, GL::square_meter const& RHS) -> GL::cubic_meter {
                return LHS * RHS;
            }, LHS, RHS).and_then(job1, [](GL::cubic_meter const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
                if (result != 200_cu_m) std::cout << "MATH AINT MATHIN #3\n";
            }).wait();
        }
        // 0.033554 / 0.033554
        if (1){
            auto LHS = GL::any::instance(10.0);
            auto RHS = GL::any::instance(20.0);        
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 1'000'000'000, [](size_t i, double const& LHS, double const& RHS) -> double {
                return LHS * RHS;
            }, LHS, RHS).and_then(job1, [](double const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
                if (result != 200.0) std::cout << "MATH AINT MATHIN #4\n";
            }).wait();
        }
        
        std::cout << "\n\n";
        if (1) {
            struct ex {
                static auto function(size_t i) -> int { return (int)i; };
            };
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 10'000'000, [](size_t i) -> int {
                return ex::function(i);
            }).and_then(job1, [](int const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
            }).wait();
        }
        if (1) {
            auto wrapped = GL::make_shared_forwarded(GL::wrap_function(GL::Function::function_wrapper_s{ "", {}, "", false}, [](size_t i) -> int {
                return (int)i;
            }));
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 1'000'000, [](size_t i, GL::Function const& func) -> int {
                return func.do_call<int>(i);
            }, wrapped).and_then(job1, [](int const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
            }).wait();
        }
        if (1) {
            auto wrapped = GL::make_shared_forwarded(GL::wrap_function(GL::Function::function_wrapper_s{ "", {}, "", true}, [](size_t i) -> int {
                return (int)i;
            }));            
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 10'000'000, [](size_t i, GL::Function const& func) -> int {
                return func.do_call<int>(i);
            }, wrapped).and_then(job1, [](int const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
            }).wait();
        }

        std::cout << "\n\n";
        if (1) {
            struct ex {
                static auto function(size_t i, GL::nanosecond const&) -> int { return (int)i; };
            };
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 10'000'000, [](size_t i, GL::any const& r) -> int {
                return ex::function(i, r.cast<GL::nanosecond>());
            }).and_then(job1, [](int const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
            }).wait();
        }
        if (1) {
            auto wrapped = GL::make_shared_forwarded(GL::wrap_function(GL::Function::function_wrapper_s{ "", {}, "", false }, [](size_t i, GL::nanosecond const&) -> int {
                return (int)i;
            }));
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 1'000'000, [](size_t i, GL::nanosecond const& r, GL::Function const& func) -> int {
                return func.do_call<int>(i, r);
            }, wrapped).and_then(job1, [](int const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
            }).wait();
        }
        if (1) {
            auto wrapped = GL::make_shared_forwarded(GL::wrap_function(GL::Function::function_wrapper_s{ "", {}, "", true }, [](size_t i, GL::nanosecond const&) -> int {
                return (int)i;
            }));
            auto job1 = GL::parallel::async([]() -> GL::nanosecond {
                return GL::nanosecond((long double)GL::clock::ns());
            });
            job1.then(0, 10'000'000, [](size_t i, GL::any const& r, GL::Function const& func) -> int {
                return func.do_call<int>(i, r);
            }, wrapped).and_then(job1, [](int const& result, GL::nanosecond const& t0) {
                GL::nanosecond t1((long double)GL::clock::ns());
                std::cout << GL::second(t1 - t0) << std::endl;
            }).wait();
        }
        

        // return 0;

        // Conway's Game of Life
        // Demonstrates using the GPU matrix with the GL::parallel::single_threaded::async tools for a real-time simulation. 
        if (1) {
            using namespace GL;
            using namespace GL::GPU;

            GL::any framerates = 
                GL::any::instance(GL::make_shared<std::deque<float>>());
            GL::any frame = 
                GL::any::instance(GL::make_shared<int>(1));
            GL::any sw = 
                GL::any::instance(GL::make_shared<GL::stopwatch>());

            auto setup_task = GL::parallel::single_threaded::async([]() {
                std::ios_base::sync_with_stdio(false);
                std::cin.tie(NULL);
                CONSOLE_CURSOR_INFO cursorInfo;
                GetConsoleCursorInfo(GetStdHandle(STD_OUTPUT_HANDLE), &cursorInfo);
                cursorInfo.bVisible = false;
                SetConsoleCursorInfo(GetStdHandle(STD_OUTPUT_HANDLE), &cursorInfo);
            });
            auto screen_task = setup_task.then([]() {
                CONSOLE_SCREEN_BUFFER_INFO screen;
                GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &screen);
                return screen;
            });
            struct screen_dimensions {
                int w;
                int h;
            };
            auto game_dimension_task = screen_task.then([](CONSOLE_SCREEN_BUFFER_INFO const& screen) {
                return screen_dimensions{
                    ((screen.dwSize.X > 1) ? (screen.dwSize.X / 2) : 1), 
                    ((screen.dwSize.Y > 3) ? screen.dwSize.Y - 3 : 1)
                };                
            });
            auto state_task = game_dimension_task.then([](screen_dimensions const& dimensions) {
                return (matrix<float>::random(dimensions.h, dimensions.w, 1) > 0.4f).cast<unsigned int>();
            });
            auto kernel_task = GL::parallel::single_threaded::async([]() -> matrix_kernel<float> {
                return matrix<float>::from_vector({
                    1, 1, 1,
                    1, 0, 1,
                    1, 1, 1
                }, 3);
            });

            // Run the game of life            
            for (;;) {
                SetConsoleCursorPosition(GetStdHandle(STD_OUTPUT_HANDLE), { 0, 0 });
                sw.cast<GL::stopwatch>().reset();

                screen_task = screen_task.then([]() {
                    CONSOLE_SCREEN_BUFFER_INFO screen;
                    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &screen);                    
                    return screen;
                });

                auto new_screen_dimensions_task = screen_task.then([](CONSOLE_SCREEN_BUFFER_INFO const& screen, GL::stopwatch& sw) {
                    return screen_dimensions{
                        ((screen.dwSize.X > 1) ? (screen.dwSize.X / 2) : 1),
                        ((screen.dwSize.Y > 3) ? screen.dwSize.Y - 3 : 1)
                    };
                }, sw);

                auto window_update_task = game_dimension_task.and_then(new_screen_dimensions_task, state_task, [](screen_dimensions& old_dimensions, screen_dimensions const& new_dimensions, matrix<unsigned int>& state, GL::stopwatch& sw, std::deque<float>& framerates) -> screen_dimensions {
                    if ((old_dimensions.w != new_dimensions.w) || (old_dimensions.h != new_dimensions.h)) {
                        old_dimensions.w = new_dimensions.w;
                        old_dimensions.h = new_dimensions.h;

                        auto temp = state.resize(old_dimensions.h, old_dimensions.w, 1);
                        state = temp;

                        framerates.clear();
                    }                    
                    return old_dimensions;
                }, sw, framerates);

                auto nHood_task = window_update_task.and_then(state_task, kernel_task, [](screen_dimensions const& game_size, matrix<unsigned int>& state, matrix_kernel<float>& kernel) {
                    return state.convolve(static_matrix_kernel<float>{ &kernel });
                    // return state.convolve(kernel);
                });

                // Generate conditions for life
                // state == 1 && nHood < 2 ->> state = 0
                // state == 1 && nHood > 3 ->> state = 0
                // else if state == 1 ->> state = 1
                // state == 0 && nHood == 3 ->> state = 1
                auto C0_task = nHood_task.then([](matrix<unsigned int> const& nHood) { 
                    return nHood == 2; 
                });
                auto C1_task = nHood_task.then([](matrix<unsigned int> const& nHood) { 
                    return nHood == 3; 
                });

                //auto a0 = (state == 1) && (nHood < 2);  // Die of under population
                //auto a1 = (state > 0) && (C0 || C1);   // Continue to live
                //auto a2 = (state <= 0) && C1;           // Reproduction
                //auto a3 = (state == 1) && (nHood > 3);  // Over-population
                auto update_state_task = state_task.and_then(C0_task, C1_task, [](matrix<unsigned int>& state, matrix<unsigned int> const& C0, matrix<unsigned int> const& C1) {
                    state *= C0;
                    state += C1;
                });

                class MatrixImage {
                public:
                    std::vector<matrix<float>> mip_maps;
                    MatrixImage() : mip_maps{} {};
                    MatrixImage(matrix<float>&& srce) : mip_maps{} {
                        calculate_mip_maps(std::move(srce));
                    };
                    MatrixImage(MatrixImage const&) = delete;
                    MatrixImage(MatrixImage&&) = delete;
                    MatrixImage& operator=(MatrixImage const&) = delete;
                    MatrixImage& operator=(MatrixImage&&) = delete;
                    ~MatrixImage() = default;

                    matrix<float> debug_display() const {
                        matrix<float> out = mip_maps[0];
                        for (int i = 1; i < mip_maps.size(); ++i) {
                            out = out.join(1, mip_maps[i].resize(mip_maps[0].size(0), mip_maps[i].size(1) + 16, 1));
                        }
                        return out;
                    };
                    matrix<float> sum() const {
                        std::vector<matrix<float>> mips;
                        matrix<float> out = mip_maps[0];
                        for (int i = 1; i < mip_maps.size(); ++i) {
                            mips.emplace_back(mip_maps[i].resize_stretch(mip_maps[0].size(0), mip_maps[0].size(1), 1));
                            out += mips[mips.size() - 1];
                        }
                        return out;
                    };

                private:
                    void calculate_mip_maps(matrix<float>&& srce) {
                        mip_maps.reserve(32);
                        mip_maps.push_back(std::move(srce));
                        const matrix<float>* current = &mip_maps[0];
                        //auto kernel = matrix<float>::guassian_kernel<13, 13>();
                        while ((current->size(0) > 1) && (current->size(1) > 1)) {
                            //auto blurred = current->convolve(kernel);
                            //mip_maps.push_back(blurred.resize_stretch((unsigned int)std::floorf(((float)blurred.size(0) / 2.0f) + 0.5f), (unsigned int)std::floorf(((float)blurred.size(1) / 2.0f) + 0.5f), 1u)); //  current->halfsize<false>());

                            mip_maps.push_back(current->halfsize()); // faster but less accurate
                            current = &mip_maps.back();
                        }
                    };

                };

                // update the screen
                update_state_task.and_then(window_update_task, state_task, [](screen_dimensions const& game_size, matrix<unsigned int>& state) {
                    MatrixImage img(state.cast<float>());
                    std::cout << img.sum().resize_stretch(game_size.h, game_size.w, 1).ASCII().to_string({}, true) << std::endl;
                }).then([](GL::stopwatch& sw, std::deque<float>& framerates, int& frame) {
                    auto this_frame = 1.0l / sw.stop();
                    ++frame;

                    if (this_frame > 1.0l) framerates.push_back((float)this_frame);
                    if (framerates.size() > 3600) {
                        framerates.pop_front();
                    }
                    if (framerates.size() > 60) {                        
                        std::deque<float> copy(framerates);
                        std::sort(copy.begin(), copy.end());
                        float q0 = 0;
                        float q1 = 0;
                        float q2 = 0;
                        float q3 = 0;
                        float q4 = 0;
                        float q5 = 0;
                        if (copy.size() >= 4) {
                            q0 = copy.at(0);
                            q1 = copy.at(copy.size() / 2000);
                            q2 = copy.at(copy.size() / 200);
                            q3 = copy.at(copy.size() / 100);
                            q4 = copy.at(copy.size() / 2);
                            q5 = copy.at(copy.size() - 1);
                        }
                        std::cout << GL::printf("min{ %f }  0.05%%{ %f }  0.5%%{ %f }  1.0%%{ %f }  50%%{ %f }  max{ %f }  ", q0, q1, q2, q3, q4, q5) + GL::arena_memory_pool::debug() + "         \t" << std::endl;
                    }
                    std::cout << std::flush;
                }, sw, framerates, frame).wait();

                // throttle framerate?
                if (false) { 
                    while (sw.cast<GL::stopwatch>().stop() < (1.0 / 60.0)) {
                        std::this_thread::yield();
                    }
                }
            }
        }

        if (false) {
            auto Task1 = GL::parallel::single_threaded::async([]() {
                return GL::GPU::matrix<float>::constant((float)GL::util::rand_very_fast(2,30), 100, 100);
            });
            auto Task2 = GL::parallel::single_threaded::async([]() {
                return GL::GPU::matrix<float>::constant((float)GL::util::rand_very_fast(2, 30), 100, 100);
            });
            auto mult = Task1.and_then(Task2, [](GL::GPU::matrix<float> const& lhs, GL::GPU::matrix<float> const& rhs) {
                return lhs * rhs;
            });
            auto mad = mult.and_then(Task1, [](GL::GPU::matrix<float> const& lhs, GL::GPU::matrix<float> const& rhs) {
                return lhs + rhs;
            });
            mad.then([](GL::GPU::matrix<float> const& mad) {
                if (auto r = mad.read()) {
                    std::cout << GL::printf("%f\n", r[0]);
                }
            }).wait();            
        }

        while (false) {
            auto Task1 = GL::parallel::single_threaded::async([]() /*-> int*/ {
                //::Sleep(100);
                std::cout << __LINE__ << std::endl;
                return GL::string("TEST");
            });
            auto Task2 = GL::parallel::single_threaded::async([]() /*-> int*/ {
                //::Sleep(1000);
                std::cout << __LINE__ << std::endl;
                //return 200.0;
            });
            auto Task3 = Task1.and_then(Task2, [](GL::string const& t1, /*double const& t2, */int const& t3/*, int t4*/ ) {
                //::Sleep(100);

                std::cout << __LINE__ << std::endl;

                return 300.0f;
            }, (int)300/*, (int)400*/);
            auto Task4 = Task1.and_then(Task2, Task3, [](GL::string const& t1, /*double const& t2, */float const& t3, int t4) {
                std::cout << t1 << std::endl;
                // std::cout << t2 << std::endl;
                std::cout << t3 << std::endl;
                std::cout << t4 << std::endl;
                std::cout << __LINE__ << std::endl;
            }, (int)400);
            Task4.wait();












            //auto Task4 = Task1.then([](int parent_result_1) {
            //    //::Sleep(100);
            //    std::cout << __LINE__ << std::endl;
            //});
            //Task4.wait();

            //auto Task5 = Task1.and_then(Task2, [](int parent_result_1) {
            //    //::Sleep(100);
            //    std::cout << __LINE__ << std::endl;
            //});
            //Task5.wait();
        }
    }
#if 0
    while (true) {
        while (false) {
            auto Task1 = GL::parallel::async([](GL::any const& rhs) -> GL::any {
                ::Sleep(200);
                //std::cout << "1\n";
                return rhs;                
            }, GL::any::instance(GL::make_shared<GL::stopwatch>())).then([](GL::any const& rhs) -> GL::any {
                ::Sleep(200);
                return GL::parallel::async([](GL::any const& rhs) -> GL::any {
                    ::Sleep(200);
                    return rhs;
                }, (GL::any)rhs).get_any();
            }).then([](GL::stopwatch& rhs) {
                ::Sleep(200);
                long double s = rhs.stop();
                std::cout << GL::printf("TASK1: %f s\n", (float)s);
            });// .wait();

            auto Task2 = GL::parallel::async([](GL::any const& rhs) -> GL::any {
                ::Sleep(100);
                return rhs;                
            }, GL::any::instance(GL::make_shared<GL::stopwatch>())).then([](GL::any const& rhs) -> GL::any {
                ::Sleep(100);
                return GL::parallel::async([](GL::any const& rhs) -> GL::any {
                    ::Sleep(100);
                    return rhs;
                }, (GL::any)rhs).get_any();
            }).then([](GL::stopwatch& rhs) {
                ::Sleep(100);
                long double s = rhs.stop();
                std::cout << GL::printf("TASK2: %f s\n", (float)s);
            });// .wait();

            Task1.wait();
            Task2.wait();
        }

        if (auto sw = GL::stopwatch::debug_timer("SINGLE_THREADED"); true) {
            GL::parallel::single_threaded::async([](GL::any const& rhs) -> GL::any {
                //::Sleep(1000);
                //std::cout << "1\n";
                return rhs;                
            }, GL::any::instance(GL::make_shared<GL::stopwatch>())).then([](GL::any const& rhs) -> GL::any {
                //std::cout << "2\n";
                return GL::parallel::single_threaded::async([](GL::any const& rhs) -> GL::any {
                    //std::cout << "3\n";
                    return rhs;
                }, (GL::any)rhs).get_any();
            }).then([](GL::stopwatch& rhs) {
                //std::cout << "4\n";
                long double s = rhs.stop();
                std::cout << GL::printf("_ST_: %f s\n", (float)s);
            });// .wait();
        }
        if (auto sw = GL::stopwatch::debug_timer("MULTI_THREADED"); true) {
            GL::parallel::async([](GL::any const& rhs) -> GL::any {
                //::Sleep(1000);
                return rhs;
            }, GL::any::instance(GL::make_shared<GL::stopwatch>())).then([](GL::any const& rhs) -> GL::any {
                return GL::parallel::async([](GL::any const& rhs) -> GL::any {
                    return rhs;
                }, (GL::any)rhs).get_any();
            }).then([](GL::stopwatch& rhs) {
                long double s = rhs.stop();
                std::cout << GL::printf("_MT_: %f s\n", (float)s);
                });// .wait();
        }
        if (auto sw = GL::stopwatch::debug_timer("SINGLE_THREADED gpu_job"); true) {
            auto job_a = GL::parallel::single_threaded::async([]() {
                return GL::GPU::matrix<float>::constant(5, 10, 10);
            });
            auto job_b = GL::parallel::single_threaded::async([]() {
                return GL::GPU::matrix<float>::constant(6, 10, 10);
            });
            GL::parallel::single_threaded::async([](GL::GPU::matrix<float> const& lhs, GL::GPU::matrix<float> const& rhs) {
                return lhs * rhs;
            }, job_a.get_any(), job_b.get_any()).then([](GL::GPU::matrix<float>& job_mult) {
                if (auto read = job_mult.read()) {
                    std::cout << read[0] << std::endl;
                }
            }).wait();
        };
        
        //GL::value progress{ 0 };
        //auto task_1 = GL::parallel::async(0, 10'000, [&progress]() {
        //    auto curr_prog = ++progress;
        //    if (curr_prog % 1000 == 0) 
        //        std::cout << GL::printf("%i percent\n", (int)(100.0f * ((float)curr_prog / 10'000.0f)));            
        //}).then([&progress]() {
        //    std::cout << GL::printf("result: %f\n", (float)progress);
        //});

        //// casting is automatic for all of these
        //GL::parallel::single_threaded::impl::task([]() -> GL::millisecond {
        //    std::cout << "First...\n";
        //    return GL::millisecond(1'000);
        //})->then([](GL::second t0) -> GL::millisecond {
        //    using namespace GL::literals;
        //    if (t0 != 1'000_ms) std::cout << "SHOULD HAVE MATCHED 325\n";
        //    std::cout << "Second...\n";
        //    return t0;
        //})->then(0, 9'000, [](size_t i, GL::millisecond& t0, GL::parallel::single_threaded::job_base& parent) -> GL::any {
        //    t0 += 1;
        //    return parent.result;
        //})->then([](GL::any const& t0) {
        //    using namespace GL::literals;
        //    if (t0.cast<GL::millisecond>() != 10'000_ms) std::cout << "SHOULD HAVE MATCHED " << __LINE__ << std::endl;
        //    std::cout << "Third and done.\n";
        //});

        //// casting is automatic for all of these
        //GL::parallel::single_threaded::async([]() -> GL::millisecond {
        //    std::cout << "First...\n";
        //    return GL::millisecond(1'000);
        //}).then([](GL::second t0) -> GL::millisecond {
        //    using namespace GL::literals;
        //    if (t0 != 1'000_ms) std::cout << "SHOULD HAVE MATCHED " << __LINE__ << std::endl;
        //    std::cout << "Second...\n";
        //    return t0;
        //}).then(0, 9'000, [](size_t i, GL::millisecond& t0, GL::parallel::single_threaded::job_base& parent) -> GL::any {
        //    t0 += 1;
        //    return parent.result;
        //}).then([](GL::any const& t0) {
        //    using namespace GL::literals;
        //    if (t0.cast<GL::millisecond>() != 10'000_ms) std::cout << "SHOULD HAVE MATCHED " << __LINE__ << std::endl;
        //    std::cout << "Third and done.\n";
        //});


        //// casting is automatic for all of these
        //GL::parallel::impl::task([]() -> GL::millisecond {
        //    std::cout << "First...\n";
        //    return GL::millisecond(1'000);
        //})->then([](GL::second t0) -> GL::millisecond {
        //    using namespace GL::literals;
        //    if (t0 != 1'000_ms) std::cout << "SHOULD HAVE MATCHED " << __LINE__ << std::endl;
        //    std::cout << "Second...\n";
        //    return t0;
        //})->then(0, 9'000, [](size_t i, GL::millisecond& t0, GL::parallel::job_base& parent) -> GL::any {
        //    t0 += 1;
        //    return parent.result;
        //})->then([](GL::any const& t0) {
        //    using namespace GL::literals;
        //    if (t0.cast<GL::millisecond>() != 10'000_ms) std::cout << "SHOULD HAVE MATCHED " << __LINE__ << std::endl;
        //    std::cout << "Third and done.\n";
        //});













        std::cout << GL::parallel::async([]() -> GL::millisecond {
            return GL::millisecond(1'000);
        }).get() << std::endl;
        std::cout << GL::parallel::async(0ull, 10'000ull, []() -> GL::millisecond {
            return GL::millisecond(1'000);
        }).get() << std::endl;

        while (0) {
            if (0){
                int expected_1 = 0;
                int expected_2 = 0;
                auto task1 = GL::parallel::async([]() -> GL::any {
                    return GL::any::instance(GL::foot(0.0f));
                });
                auto task2 = GL::parallel::single_threaded::async([]() -> GL::any {
                    return GL::any::instance(GL::foot(0.0f));
                });
                task1.wait();
                task2.wait();

                while (1) {
                    for (int i = 0; i < 100; ++i) {                        
                        task1 = task1.then(0, 10, [](size_t i , GL::any const& from) -> GL::any {
                            from.cast<GL::foot>() += 1;
                            return from;
                        });
                    }
                    expected_1 += 1'000;
                    if (expected_1 % 10'000 == 0) std::cout << "MT: " << task1.get().cast<GL::foot>() << std::endl;                  

                    for (int i = 0; i < 100; ++i) {
                        task2 = task2.then(0, 10, [](size_t i, GL::any const& from) -> GL::any {
                            from.cast<GL::foot>() += 1;
                            return from;
                        });
                    }
                    expected_2 += 1'000;
                    if (expected_1 % 10'000 == 0) std::cout << "ST: " << task2.get().cast<GL::foot>() << std::endl;                    
                }




                GL::stopwatch_group group("MULTI-THREADED");
                for (int j = 0; j < 100; ++j) {
                    auto timer = group.debug_timer();
    #if 1
                    //std::array<GL::parallel::iTask, 1000> tasks;
                    for (int i = 0; i < 1'000; ++i) {
                        // handles the type conversions automatically before type erasure
                        /*tasks[i] = */GL::parallel::async([](double i) {
                            return i;
                        }, i);
                    }
                    /*auto task = */GL::parallel::async(0, 40'000, +[](size_t const& i, GL::string const& str)/* -> size_t*/ {
                        // std::cout << i << std::endl;
                        return i;
                        }, std::string_view("TEST"));// .wait();
                    //std::cout << task.get() << std::endl;

                    GL::parallel::async(0, 40'000, [](size_t const& i) -> long {
                        //std::cout << "FIRST\n";
                        return 1;
                    }).then(0, 40'000, [](size_t const& i, long const& r) -> float {
                        if (r != 1) std::cout << "SECOND\n";
                        return 10.0f;
                    }).then([](GL::any const& r) -> GL::any {
                        if (r.cast<float>() != 10.0f) std::cout << "THIRD\n";
                        return r;
                    }).then([](GL::shared_ptr<float> r) -> GL::foot {
                        if (*r != 10.0f) std::cout << "LAST\n\n";
                        return GL::foot(100);
                    });// .wait();


                    //auto task1 = GL::parallel::do_tasks(0, 1'000'000, [](size_t const& i) -> long {
                    //    //std::cout << "FIRST\n";
                    //    return 1;
                    //});
                    ////task1.wait();
                    //auto task2 = task1.thens(0, 1'000'000, [](size_t const& i, long const& r) -> float {
                    //    if (r != 1) std::cout << "SECOND\n";
                    //    return 10.0f;
                    //});
                    ////task2.wait();
                    //auto task3 = task2.then([](GL::any const& r) -> GL::any {
                    //    if (r.cast<float>() != 10.0f) std::cout << "THIRD\n";
                    //    return r;
                    //});
                    ////task3.wait();
                    //auto task4 = task3.then([](GL::any const& r) -> GL::foot {
                    //    if (r.cast<float>() != 10.0f) std::cout << "LAST\n\n";
                    //    return GL::foot(100);
                    //});
                    ////task4.wait();





                    //for (int i = 0; i < 1'000; ++i) {
                    //    tasks[i].wait();
                    //}
                    //task.wait();

                    // ::Sleep(1000);



                    // task.wait();


                    //GL::parallel::async([]() -> int {
                    //    std::cout << 1 << std::endl;
                    //    return 100;
                    //})->then(0, 1'000'000, [](size_t i, GL::any r) -> GL::any {
                    //    //std::cout << *r << std::endl;
                    //    return r;
                    //})->then([](GL::any r) -> GL::any {
                    //    std::cout << 3 << std::endl;
                    //    return r;
                    //})->then([](GL::any r) {
                    //    std::cout << 4 << std::endl;
                    //    std::cout << r.cast<int>() << std::endl;
                    //});
    #elif 1
                    // GL::shared_ptr<int> -> GL::shared_ptr<int>
                    auto task1 = GL::parallel::async([]() {
                        std::cout << 1 << std::endl;
                        return GL::make_shared<int>(100);
                    });
                    auto task2 = task1->then(0, 1'000'000, [](size_t i, GL::any const& r) {
                        //std::cout << *r << std::endl;
                    });
                    auto task3 = task2->then([Task = task1]() -> GL::any {
                        std::cout << 3 << std::endl;
                        return Task->get_any();
                    });
                    auto task4 = task3->then([Task = task1]() {
                        std::cout << 4 << std::endl;
                        std::cout << Task->get() << std::endl;
                    });
    #elif 0
                    // GL::any -> GL::any
                    auto task1 = GL::parallel::async([]() -> int {
                        std::cout << 1 << std::endl;
                        return 100;
                    });
                    auto task2 = task1->then(0, 1'000'000, [](size_t i, GL::any const& r) -> GL::any {
                        std::cout << r.cast<int>() << std::endl;
                        return r;
                    });
                    auto task3 = task2->then([](GL::shared_ptr<int> r) -> GL::shared_ptr<int> {
                        return r;
                    });
                    auto task4 = task3->then([](int& r) {
                        std::cout << r << std::endl;
                    });
    #elif 0
                    // 
                    auto task1 = GL::parallel::async([]() -> int {
                        std::cout << 1 << std::endl;
                        return 100;
                    });
                    auto task2 = task1->then(0, 1'000, [](size_t i, std::shared_ptr<int> r) -> std::shared_ptr<int> {
                        std::cout << *r << std::endl;
                        return r;
                    });
                    //using arg_conversion_t = typename GL::parallel::impl::function_traits<decltype(std::function(&decltype(task2)::element_type::cast_return))>::result_type;
                    //sizeof(arg_conversion_t);
                    auto task3 = task2->then([task1]() -> GL::any {
                        return task1->get_any();
                    });
                    //using arg_conversion_t = typename GL::parallel::impl::function_traits<decltype(std::function(&decltype(task3)::element_type::cast_return))>::result_type;
                    //sizeof(arg_conversion_t);
                    auto task4 = task3->then([](int& r) {
                        std::cout << r << std::endl;
                    });
                    //using arg_conversion_t = typename GL::parallel::impl::function_traits<decltype(std::function(&decltype(task4)::element_type::cast_return))>::result_type;
    #else
                    auto task1 = GL::parallel::async([]() -> int {
                        std::cout << 1 << std::endl;
                        return 100;
                    });
                    task1->then(0, 1'000'000, [](size_t i, int& r) {
                        std::cout << r << std::endl;
                    })->then([task1]() {
                        return task1->get_any();
                    })->then([](int& r) {
                        std::cout << r << std::endl;
                    });
    #endif
                }
            }
            if (1) {
                GL::stopwatch_group group("SINGLE THREADED");
                for (int j = 0; j < 100; ++j) {
                    auto timer = group.debug_timer();

                    for (int i = 0; i < 1'000; ++i) {
                        // handles the type conversions automatically before type erasure
                        GL::parallel::single_threaded::async([](double i) {
                            return i;
                        }, i);
                    }
                    GL::parallel::single_threaded::async(0, 40'000, +[](size_t const& i, GL::string const& str)/* -> size_t*/ {
                        // std::cout << i << std::endl;
                        return i;
                    }, std::string_view("TEST"));

                    GL::parallel::single_threaded::async(0, 40'000, [](size_t const& i) -> long {
                        //std::cout << "FIRST\n";
                        return 1;
                    }).then(0, 40'000, [](size_t const& i, long const& r) -> float {
                        if (r != 1) std::cout << "SECOND\n";
                        return 10.0f;
                    }).then([](GL::any const& r) -> GL::any {
                        if (r.cast<float>() != 10.0f) std::cout << "THIRD\n";
                        return r;
                    }).then([](GL::shared_ptr<float> r) -> GL::foot {
                        if (*r != 10.0f) std::cout << "LAST\n\n";
                        return GL::foot(100);
                    }).wait(); // waiting on a single-threaded job will always result in spin-waiting in any thread other than waiting from the dedicated single-thread.
                }
            }
            if (1) {
                GL::stopwatch_group group("MULTI-THREADED");
                for (int j = 0; j < 100; ++j) {
                    auto timer = group.debug_timer();

                    for (int i = 0; i < 1'000; ++i) {
                        // handles the type conversions automatically before type erasure
                        GL::parallel::async([](double i) {
                            return i;
                        }, i);
                    }
                    GL::parallel::async(0, 40'000, +[](size_t const& i, GL::string const& str)/* -> size_t*/ {
                        // std::cout << i << std::endl;
                        return i;
                    }, std::string_view("TEST"));

                    GL::parallel::async(0ull, 40'000ull, [](size_t const& i) -> long {
                        //std::cout << "FIRST\n";
                        return 1;
                    }).then(0, 40'000, [](size_t const& i, long const& r) -> float {
                        if (r != 1) std::cout << "SECOND\n";
                        return 10.0f;
                    }).then([](GL::any const& r) -> GL::any {
                        if (r.cast<float>() != 10.0f) std::cout << "THIRD\n";
                        return r;
                    }).then([](GL::shared_ptr<float> r) -> GL::foot {
                        if (*r != 10.0f) std::cout << "LAST\n\n";
                        return GL::foot(100);
                    }).wait(); // waiting on a multi-threaded job will result in cooperative work from any thread that calls wait(). 
                }
            }
        }


        // casting is automatic for all of these
        auto job123 = GL::parallel::async([]() -> GL::millisecond {
            std::cout << "First...\n";
            return GL::millisecond(1'000);
        });
        auto job234 = job123.then([](GL::second t0) -> GL::millisecond {
            using namespace GL::literals;
            if (t0 != 1'000_ms) std::cout << "SHOULD HAVE MATCHED " << __LINE__ << std::endl;
            std::cout << "Second...\n";
            return t0;
        });
        auto job345 = job234.then(0, 9'000, [](size_t const& i, GL::any const& t0) -> GL::any {
            t0.cast<GL::millisecond>() += 1;
            return t0;
        });
        auto job456 = job345.then([](GL::any const& t0) {
            using namespace GL::literals;
            if (t0.cast<GL::millisecond>() != 10'000_ms) std::cout << "SHOULD HAVE MATCHED " << __LINE__ << std::endl;
            std::cout << "Third and done.\n";
        });

        //if (auto sw = GL::stopwatch::debug_timer("MULTI_THREADED gpu_job 0.25"); false) {
        //    size_t len_bytes = 100;
        //    auto job1 = GL::parallel::async([&len_bytes]() {
        //        return len_bytes;
        //    });
        //    auto job2 = GL::parallel::async([job1]() {
        //        return GL::parallel::async([job1]() {
        //            return (float)job1.get();
        //        }).get();
        //    });
        //    auto job3 = GL::parallel::async([job2]() {
        //        std::cout << job2.get() << std::endl;
        //    });
        //}
        //if (auto sw = GL::stopwatch::debug_timer("MULTI_THREADED gpu_job 0.5"); false) {
        //    size_t len_bytes = 100;
        //    GL::parallel::async([&len_bytes]() {
        //        return len_bytes;
        //    }).then([](size_t& rhs) {
        //        return GL::parallel::async([RHS = (size_t)rhs]() {
        //            return (float)RHS;
        //        }).get();
        //    }).then([](float& rhs) {
        //        std::cout << rhs << std::endl;
        //    });
        //}
    }
#endif





    if (1) {
        using namespace GL;
        using namespace GL::GPU;

        std::ios_base::sync_with_stdio(false);
        std::cin.tie(NULL);
        CONSOLE_SCREEN_BUFFER_INFO screen; GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &screen);
        CONSOLE_CURSOR_INFO cursorInfo;
        GetConsoleCursorInfo(GetStdHandle(STD_OUTPUT_HANDLE), &cursorInfo);
        cursorInfo.bVisible = false;
        SetConsoleCursorInfo(GetStdHandle(STD_OUTPUT_HANDLE), &cursorInfo);

        int game_w = screen.dwSize.X / 2, game_h = screen.dwSize.Y - 3;
        std::deque<float> framerates;

        // Initialize the kernel array
        matrix_kernel<float> kernel(matrix<float>::from_vector({
            1, 1, 1,
            1, 0, 1,
            1, 1, 1
            }, 3));
        auto state = (matrix<float>::random(game_h, game_w, 1) > 0.4f).cast<unsigned int>();

        int frame = 1;
        // Run the game of life
        for (;;) {
            GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &screen);
            int game_w2 = (screen.dwSize.X / 2), game_h2 = ((screen.dwSize.Y > 3) ? screen.dwSize.Y - 3 : 1);
            if (game_w2 != game_w || game_h != game_h2) {
                game_w = game_w2;
                game_h = game_h2;

                auto temp = state.resize(game_h, game_w, 1);
                state = temp;

                framerates.clear();
            }

            GL::stopwatch sw;

            // Convolve aligns the kernel ontop of each pixel, multiplies the neighboring pixels by the kernel, and sums the results. The edges are correctly handled using weighted-balancing on the kernel itself.
            auto nHood = state.convolve(static_matrix_kernel<float>{ &kernel });

            // Generate conditions for life
            // state == 1 && nHood < 2 ->> state = 0
            // state == 1 && nHood > 3 ->> state = 0
            // else if state == 1 ->> state = 1
            // state == 0 && nHood == 3 ->> state = 1
            auto C0 = (nHood == 2);
            auto C1 = (nHood == 3);

            //auto a0 = (state == 1) && (nHood < 2);  // Die of under population
            //auto a1 = (state > 0) && (C0 || C1);   // Continue to live
            //auto a2 = (state <= 0) && C1;           // Reproduction
            //auto a3 = (state == 1) && (nHood > 3);  // Over-population

            // display = (a0 + a1).join(2, a1 + a2).join(2, a3).cast(ArrayTypes::FLOAT);
            //auto R = a0 * a1;
            //auto G = a1 * a2;
            //auto B = a3;

            // Update state
            state *= C0.cast<unsigned int>();
            state += C1.cast<unsigned int>();

            // console_clear();
            SetConsoleCursorPosition(GetStdHandle(STD_OUTPUT_HANDLE), { 0, 0 });

#if 1
#if 0
            auto statef = state.cast<float>();
            auto blur_1 = statef.convolve(matrix<float>::guassian_kernel(3, 3));
            auto blur_2 = blur_1.convolve(matrix<float>::guassian_kernel(7, 7));
            auto blur_3 = blur_2.convolve(matrix<float>::guassian_kernel(11, 11));
            auto blur_4 = blur_3.convolve(matrix<float>::guassian_kernel(23, 23));
            auto blur_5 = blur_4.convolve(matrix<float>::guassian_kernel(53, 53));
            std::cout << (statef + blur_1 + blur_2 + blur_3 + blur_4 + blur_5).ASCII().to_string({}, true) << std::endl;
#else
            //// column position (0 to game_w)
            //auto col_pos = (matrix<float>::linear(0, game_w2 * game_h2, game_h2, game_w2, 1) / (float)game_h2).floor().cast<unsigned int>();

            //// row position (0 to game_h)
            //auto row_pos = (matrix<unsigned int>::linear(0, game_w2 * game_h2, game_h2, game_w2, 1) % game_h2);            
            //// UV coordinates for the screen
            //auto screen_U = col_pos.cast<float>() / (float)game_w2;
            //auto screen_V = row_pos.cast<float>() / (float)game_h2;

            //matrix<float>::test_vector(100);
            //matrix<float>::test_vector(1000);
            //matrix<float>::test_vector(10000);
            //matrix<float>::test_vector(100000);
            //matrix<float>::test_vector(1000000);


            class MatrixImage {
            public:
                std::vector<matrix<float>> mip_maps;
                MatrixImage() : mip_maps{} {};
                MatrixImage(matrix<float>&& srce) : mip_maps{} {
                    calculate_mip_maps(std::move(srce));
                };
                MatrixImage(MatrixImage const&) = delete;
                MatrixImage(MatrixImage&&) = delete;
                MatrixImage& operator=(MatrixImage const&) = delete;
                MatrixImage& operator=(MatrixImage&&) = delete;
                ~MatrixImage() = default;

                matrix<float> debug_display() const {
                    matrix<float> out = mip_maps[0];
                    for (int i = 1; i < mip_maps.size(); ++i) {
                        out = out.join(1, mip_maps[i].resize(mip_maps[0].size(0), mip_maps[i].size(1) + 16, 1));
                    }
                    return out;
                };
                matrix<float> sum() const {
                    std::vector<matrix<float>> mips;
                    matrix<float> out = mip_maps[0];
                    for (int i = 1; i < mip_maps.size(); ++i) {
                        mips.emplace_back(mip_maps[i].resize_stretch(mip_maps[0].size(0), mip_maps[0].size(1), 1));
                        out += mips[mips.size() - 1];
                    }
                    return out;
                };

            private:
                void calculate_mip_maps(matrix<float>&& srce) {
                    mip_maps.reserve(32);
                    mip_maps.push_back(std::move(srce));
                    const matrix<float>* current = &mip_maps[0];
                    //auto kernel = matrix<float>::guassian_kernel<13, 13>();
                    while ((current->size(0) > 1) && (current->size(1) > 1)) {
                        //auto blurred = current->convolve(kernel);
                        //mip_maps.push_back(blurred.resize_stretch(std::floorf(((float)blurred.size(0) / 2.0f) + 0.5), std::floorf(((float)blurred.size(1) / 2.0f) + 0.5), 1)); //  current->halfsize<false>());

                        mip_maps.push_back(current->halfsize()); // faster but less accurate
                        current = &mip_maps[mip_maps.size() - 1];
                    }
                };

            };
            MatrixImage img(state.cast<float>());
            std::cout << img.sum().resize_stretch(game_h, game_w, 1).ASCII().to_string({}, true) << std::endl;

            //auto texture_y = (screen_U * (float)I5.size(1)).cast<unsigned int>().min(I5.size(1) - 1);
            //auto texture_x = (screen_V * (float)I5.size(0)).cast<unsigned int>().min(I5.size(0) - 1);
            //auto texture_N = ((texture_y * I5.size(0)) + texture_x).min((I5.size(1) * I5.size(0)) - 1);
            //auto scaled = I5.resample(texture_N);

            //auto A = state.resize(game_h2 / 3, game_w2, 1);
            //auto B = state.cast<float>().convolve(matrix<float>::guassian_kernel(5, 5)).resize(game_h2 / 3, game_w2, 1);
            //auto C = state.halfsize().doublesize().resize(game_h2 / 3, game_w2, 1);
            //auto print_me = A.ASCII().join(0, B.ASCII()).join(0, C.ASCII());
            //print(print_me.to_string({}, true));
#endif
#else
            std::cout << state.ASCII().to_string({}, true) << std::endl;
#endif
            // state += ((state > 0).cast<float>().convolve(matrix<float>::guassian_kernel<7,7>()) * (matrix<float>::random(game_h, game_w, 1) >= 0.995f).cast<float>()).cast<unsigned int>();
            // state = state.min(1);

            std::cout << "" << std::endl;
            auto this_frame = (float)(1.0 / sw.stop());
            framerates.push_back(this_frame);

            if (framerates.size() > 20000) framerates.pop_front();

            std::deque<float> copy(framerates);
            std::sort(copy.begin(), copy.end());
            float q0 = 0;
            float q1 = 0;
            float q2 = 0;
            float q3 = 0;
            float q4 = 0;
            float q5 = 0;
            if (copy.size() >= 4) {
                q0 = copy.at(0);
                q1 = copy.at(copy.size() / 2000);
                q2 = copy.at(copy.size() / 200);
                q3 = copy.at(copy.size() / 100);
                q4 = copy.at(copy.size() / 2);
                q5 = copy.at(copy.size() - 1);
            }
            std::cout << GL::printf("min{ %f }  0.05%%{ %f }  0.5%%{ %f }  1.0%%{ %f }  50%%{ %f }  max{ %f }  ", q0, q1, q2, q3, q4, q5) + GL::arena_memory_pool::debug() + "         \t" << std::endl;
            std::cout << std::flush;

            //while (sw.stop() < 1.0 / 60.0) {
            //    std::this_thread::yield();
            //}
        }



    }

#if 0
    if (0) {
        GL::atomic_shared_ptr<GL::any> ptr;
        // CategoricalCache<GL::atomic_shared_ptr<any>, 4> cache;
        GL::parallel::For(0, 1'000'000, [&](size_t i) {
            switch (i % 4) {
            case 0:
                ptr /**cache.at<0>(i / 10000)*/ = GL::make_shared<GL::any>(GL::any::fast_any::instance(GL::printf("%zu", i)));
                break;
            case 1:
                ptr /**cache.at<1>(i / 10000)*/ = GL::make_shared<GL::any>(GL::any::fast_any::instance(GL::printf("%zu", i)));
                break;
            case 2:
                ptr /**cache.at<2>(i / 10000)*/ = GL::make_shared<GL::any>(GL::any::fast_any::instance(GL::printf("%zu", i)));
                break;
            case 3:
                ptr /**cache.at<3>(i / 10000)*/ = GL::make_shared<GL::any>(GL::any::fast_any::instance(GL::printf("%zu", i)));
                break;
            }
            });
        //std::cout << cache.current<0>()->load_fast()->cast<GL::string&>() << std::endl;
        //std::cout << cache.current<1>()->load_fast()->cast<GL::string&>() << std::endl;
        //std::cout << cache.current<2>()->load_fast()->cast<GL::string&>() << std::endl;
        //std::cout << cache.current<3>()->load_fast()->cast<GL::string&>() << std::endl;

    }

    while (1)
        if (auto timer = GL::stopwatch().debug_timer("1B calls: \t")) {
            CategoricalCache<any> cache;

            //for (size_t i = 0; i < 1'000'000; ++i){
                // auto g = cache.guard_critical_section();
            GL::parallel::For(0, 1'000'000/*'000*/, [&](size_t i) {
                cache.insert(i % 10000, GL::make_shared<any>(any::instance(GL::printf("%zu - 0", i))));
                });




            //// GL::atomic_shared_ptr<any> ptr;
            //CategoricalCache<any> cache;
            //GL::parallel::For(0, 1'000'000/*'000*/, [&](size_t i) {
            //    switch (i % 4) {
            //    case 0:
            //        cache.at(i % 10000, [](size_t const& i) { return any::instance(GL::printf("%zu - 0", i)); }, i);
            //        break;
            //    case 1:
            //        cache.at(i % 10000, [](size_t const& i) { return any::instance(GL::printf("%zu - 1", i)); }, i);
            //        break;
            //    case 2:
            //        cache.at(i % 10000, [](size_t const& i) { return any::instance(GL::printf("%zu - 2", i)); }, i);
            //        break;
            //    case 3:
            //        cache.at(i % 10000, [](size_t const& i) { return any::instance(GL::printf("%zu - 3", i)); }, i);
            //        break;
            //    default:
            //        break;
            //    }
            //});
            //std::cout << cache.current()->cast<GL::string&>() << std::endl;
            ////std::cout << cache.current<1>()->cast<GL::string&>() << std::endl;
            ////std::cout << cache.current<2>()->cast<GL::string&>() << std::endl;
            ////std::cout << cache.current<3>()->cast<GL::string&>() << std::endl;
        };
#endif

    while (1) {
        GL::parallel_generalized_allocator alloc([](size_t sz) -> void* {
            return GL::malloc(sz);
            }, [](void* p) -> void {
                GL::mfree(p);
            });
        GL::parallel::For(0ull, 100'000ull, [&](size_t i) {
            int* p = alloc.alloc<int>((int)GL::util::rand_very_fast(1'000.0, (double)(i + 1)));
            alloc.free(p);
            });
    }

    // experimenting with an (unlikely) memory leak associated with epoch_btree_map? Or just a design flaw?
    while (true) {

#if 0
#include <iostream>
#include <cmath>
#include <cstdint>
#include <limits>

        // Decomposes a ratio into a 16-bit packed format using dynamic scale flags
        uint16_t compress_ratio_with_scale(double ratio) {
            constexpr int TOTAL_PAYLOAD_BITS = 10; // 10 bits available for the fraction split

            if (ratio <= 0.0) {
                return (1U << 12) | 0; // Fallback: 0/1 split
            }

            uint16_t best_num = 1;
            uint16_t best_den = 1;
            int best_num_bits = 1;
            uint16_t best_xn_flag = 0;
            uint16_t best_xd_flag = 0;
            double min_error = std::numeric_limits<double>::max();

            // Define the scale factors to evaluate
            const double num_scales[] = { 1.0, 1000.0 };
            const double den_scales[] = { 1.0, 1000.0 };

            // 1. Loop through both scale flags
            for (int xn = 0; xn <= 1; ++xn) {
                for (int xd = 0; xd <= 1; ++xd) {
                    double ns = num_scales[xn];
                    double ds = den_scales[xd];

                    // 2. Loop through all legal bit splits for the 10 payload bits
                    for (int num_bits = 1; num_bits <= (TOTAL_PAYLOAD_BITS - 1); ++num_bits) {
                        int den_bits = TOTAL_PAYLOAD_BITS - num_bits;

                        uint32_t max_n = (1U << num_bits) - 1;
                        uint32_t max_d = (1U << den_bits) - 1;

                        for (uint32_t d = 1; d <= max_d; ++d) {
                            // Base target adjusted by our multiplier flags
                            double exact_num = ratio * (d * ds) / ns;

                            uint32_t n = static_cast<uint32_t>(std::round(exact_num));
                            if (n < 1) n = 1;
                            if (n > max_n) n = max_n;

                            // Calculate actual resulting ratio with multipliers applied
                            double current_ratio = (static_cast<double>(n) * ns) / (static_cast<double>(d) * ds);
                            double error = std::abs(ratio - current_ratio);

                            if (error < min_error) {
                                min_error = error;
                                best_num = static_cast<uint16_t>(n);
                                best_den = static_cast<uint16_t>(d);
                                best_num_bits = num_bits;
                                best_xn_flag = xn;
                                best_xd_flag = xd;

                                if (min_error == 0.0) {
                                    break;
                                }
                            }
                        }
                    }
                }
            }

            // 3. Pack fields into a single uint16_t
            int den_bits = TOTAL_PAYLOAD_BITS - best_num_bits;

            uint16_t packed_value = 0;
            packed_value |= (static_cast<uint16_t>(best_num_bits) & 0x0F) << 12; // Bits 12-15: 4-bit header
            packed_value |= (best_xn_flag & 1) << 11;                             // Bit 11: Numerator scale
            packed_value |= (best_xd_flag & 1) << 10;                             // Bit 10: Denominator scale
            packed_value |= (best_num & ((1U << best_num_bits) - 1)) << den_bits; // Shifted numerator payload
            packed_value |= (best_den & ((1U << den_bits) - 1));                  // Denominator payload at bottom

            return packed_value;
        }

        // Unpacks the uint16_t and decodes it back to a standard double ratio
        double decompress_scale_to_ratio(uint16_t packed_value) {
            int num_bits = (packed_value >> 12) & 0x0F;
            int xn_flag = (packed_value >> 11) & 1;
            int xd_flag = (packed_value >> 10) & 1;

            int den_bits = 10 - num_bits;

            uint16_t num_mask = (1U << num_bits) - 1;
            uint16_t den_mask = (1U << den_bits) - 1;

            uint16_t base_num = (packed_value >> den_bits) & num_mask;
            uint16_t base_den = packed_value & den_mask;

            if (base_den == 0) return 0.0;

            double final_num = static_cast<double>(base_num) * (xn_flag ? 1000.0 : 1.0);
            double final_den = static_cast<double>(base_den) * (xd_flag ? 1000.0 : 1.0);

            return final_num / final_den;
        }

        void test_ratio(double target) {
            uint16_t packed = compress_ratio_with_scale(target);
            double restored = decompress_scale_to_ratio(packed);

            int num_bits = (packed >> 12) & 0x0F;
            int xn = (packed >> 11) & 1;
            int xd = (packed >> 10) & 1;

            std::cout << "Target: " << target << "\n"
                << "  Packed Value:   0x" << std::hex << packed << std::dec << "\n"
                << "  Bit Split:      " << num_bits << " num bits / " << (10 - num_bits) << " den bits\n"
                << "  Scale Flags:    xN=" << xn << ", xD=" << xd << "\n"
                << "  Decoded Ratio:  " << restored << " (Error: " << std::abs(target - restored) << ")\n\n";
        }

        int main() {
            test_ratio(12500.5);   // High target: Evaluates seamlessly via xN flag
            test_ratio(0.00015);   // Low target: Evaluates seamlessly via xD flag
            test_ratio(3.14159);   // Normal target: Evaluates accurately with flags at 0
            return 0;
        }
#endif 


        while (false) {
            if (true) {
                GL::atomic_uint_stack
                    stack;
                std::set<unsigned int>
                    set;
                unsigned int
                    j;
                GL::parallel::For(0u, 1'000'000u, [&](unsigned int i) {
                    stack.push(i);
                    });
                while (stack.try_pop(j))
                    set.insert(j);
                if (set.size() != 1'000'000ull)
                    std::cout << "atomic_uint_stack failure" << std::endl;
            }
            if (true) {
                GL::parallel_atomic_uint_stack
                    stack2;
                std::set<unsigned int>
                    set2;
                unsigned int
                    j;
                GL::parallel::For(0u, 1'000'000u, [&](unsigned int i) {
                    stack2.push(i);
                    });
                while (stack2.try_pop(j))
                    set2.insert(j);
                if (set2.size() != 1'000'000ull)
                    std::cout << "parallel_atomic_uint_stack failure" << std::endl;
            }

            if (true) {
                GL::atomic_uint_stack
                    stack;
                concurrency::concurrent_unordered_map<unsigned int, unsigned int>
                    set;
                GL::parallel::For(0u, 1'000'000u, [&](unsigned int i) {
                    stack.push(i);
                    });
                GL::parallel::For(0u, 1'000'000u, [&](unsigned int i) {
                    if (!stack.try_pop(i))
                        std::cout << "atomic_uint_stack failure" << std::endl;
                    set[i] = i;
                    });
                if (set.size() != 1'000'000ull)
                    std::cout << "atomic_uint_stack failure" << std::endl;
            }
            if (true) {
                GL::parallel_atomic_uint_stack
                    stack2;
                concurrency::concurrent_unordered_map<unsigned int, unsigned int>
                    set2;
                GL::parallel::For(0u, 1'000'000u, [&](unsigned int i) {
                    stack2.push(i);
                    });
                GL::parallel::For(0u, 1'000'000u, [&](unsigned int i) {
                    if (!stack2.try_pop(i))
                        std::cout << "parallel_atomic_uint_stack failure" << std::endl;
                    set2[i] = i;
                    });
                if (set2.size() != 1'000'000ull)
                    std::cout << "parallel_atomic_uint_stack failure" << std::endl;
            }

            if (true) {
                GL::atomic_uint_stack
                    stack;
                concurrency::concurrent_unordered_map<unsigned int, unsigned int>
                    set;
                GL::parallel::For(0u, 1'000'000u, [&](unsigned int i) {
                    stack.push(i);
                    if (!stack.try_pop(i))
                        std::cout << "atomic_uint_stack failure" << std::endl;
                    set[i] = i;
                    });
                if (set.size() != 1'000'000ull)
                    std::cout << "atomic_uint_stack failure" << std::endl;
            }
            if (true) {
                GL::parallel_atomic_uint_stack
                    stack2;
                concurrency::concurrent_unordered_map<unsigned int, unsigned int>
                    set2;
                GL::parallel::For(0u, 1'000'000u, [&](unsigned int i) {
                    stack2.push(i);
                    if (!stack2.try_pop(i))
                        std::cout << "parallel_atomic_uint_stack failure" << std::endl;
                    set2[i] = i;
                    });
                if (set2.size() != 1'000'000ull)
                    std::cout << "parallel_atomic_uint_stack failure" << std::endl;
            }

            if (auto timer = GL::stopwatch::debug_timer("atomic_uint_stack"); true) {
                GL::atomic_uint_stack
                    stack;
                unsigned int j;
                for (int k = 0; k < 100; ++k) {
                    while (stack.try_pop(j)) {
                        std::cout << j << std::endl;
                    }
                    for (int i = 0; i < 1'000'000; ++i) {
                        stack.push(i);
                    }
                    for (int i = 1'000'000 - 1; i >= 0; --i) {
                        if (stack.try_pop(j)) {
                            if (j != i)
                                std::cout << j << std::endl;
                        }
                    }
                    while (stack.try_pop(j)) {
                        std::cout << j << std::endl;
                    }
                }
            }
            if (auto timer = GL::stopwatch::debug_timer("aba_problem::stack<unsigned int>"); false) {
                GL::aba_problem::stack<unsigned int>
                    stack;

                unsigned int j;
                for (int k = 0; k < 100; ++k) {
                    while (stack.try_pop(j)) {
                        std::cout << j << std::endl;
                    }
                    for (int i = 0; i < 1'000'000; ++i) {
                        stack.push(i);
                    }
                    for (int i = 1'000'000 - 1; i >= 0; --i) {
                        if (stack.try_pop(j)) {
                            if (j != i)
                                std::cout << j << std::endl;
                        }
                    }
                    while (stack.try_pop(j)) {
                        std::cout << j << std::endl;
                    }
                }
            }
            if (auto timer = GL::stopwatch::debug_timer("parallel_atomic_uint_stack"); true) {
                GL::parallel_atomic_uint_stack
                    stack;
                unsigned int j;
                for (int k = 0; k < 100; ++k) {
                    while (stack.try_pop(j)) {
                        std::cout << j << std::endl;
                    }
                    for (int i = 0; i < 1'000'000; ++i) {
                        stack.push(i);
                    }
                    for (int i = 1'000'000 - 1; i >= 0; --i) {
                        if (stack.try_pop(j)) {
                            //if (j != i)
                                //std::cout << j << std::endl;
                        }
                        else {
                            std::cout << i << std::endl;
                        }
                    }
                    while (stack.try_pop(j)) {
                        std::cout << j << std::endl;
                    }
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("\tParallel atomic_uint_stack"); true) {
                GL::atomic_uint_stack
                    stack;
                GL::parallel::For(0, 100, [&]() {
                    unsigned int j;
                    for (int i = 0; i < 10'000; ++i) {
                        stack.push(i);
                    }
                    for (int i = 10'000 - 1; i >= 0; --i) {
                        if (!stack.try_pop(j)) {
                            std::cout << i << std::endl;
                        }
                    }
                    });
            }
            if (auto timer = GL::stopwatch::debug_timer("\tParallel aba_problem::stack<unsigned int>"); false) {
                GL::aba_problem::stack<unsigned int>
                    stack;
                GL::parallel::For(0, 100, [&]() {
                    unsigned int j;
                    for (int i = 0; i < 10'000; ++i) {
                        stack.push(i);
                    }
                    for (int i = 10'000 - 1; i >= 0; --i) {
                        if (!stack.try_pop(j)) {
                            std::cout << i << std::endl;
                        }
                    }
                    });
            }
            if (auto timer = GL::stopwatch::debug_timer("\tParallel parallel_atomic_uint_stack"); true) {
                GL::parallel_atomic_uint_stack
                    stack;
                GL::parallel::For(0, 100, [&]() {
                    unsigned int j;
                    for (int i = 0; i < 10'000; ++i) {
                        stack.push(i);
                    }
                    for (int i = 10'000 - 1; i >= 0; --i) {
                        if (!stack.try_pop(j)) {
                            std::cout << i << std::endl;
                        }
                    }
                    });
            }
        }
        while (true) {
            try {
                if (1) {
                    GL::versioned_wrapper<GL::foot, false>
                        Wrap;
                    std::atomic<long>
                        version = 0;
                    auto timer =
                        GL::stopwatch::debug_timer("\tversioned_wrapper<false> load_fast");
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        if (i % 10'000 == 0)
                            version.fetch_add(1, std::memory_order::memory_order_relaxed);
                        Wrap.store_f(version.load(),
                            [&]() -> GL::foot { return (float)i; });
                        if (auto p = Wrap.load_fast(); p)
                            p->second += GL::foot(1);
                        });
                }

                if (1) {
                    GL::versioned_wrapper<GL::foot, true>
                        Wrap;
                    std::atomic<long>
                        version = 0;
                    auto timer =
                        GL::stopwatch::debug_timer("\tversioned_wrapper<true> load_fast");
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        if (i % 10'000 == 0)
                            version.fetch_add(1, std::memory_order::memory_order_relaxed);
                        Wrap.store_f(version.load(),
                            [&]() -> GL::foot { return (float)i; });
                        if (auto p = Wrap.load_fast(); p)
                            p->second += GL::foot(1);
                        });
                }

                if (1) {
                    GL::versioned_wrapper<GL::foot, true>
                        Wrap;
                    std::atomic<long>
                        version = 0;
                    auto timer =
                        GL::stopwatch::debug_timer("\tversioned_wrapper<true> guard_critical_section");
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        if (i % 10'000 == 0)
                            version.fetch_add(1, std::memory_order::memory_order_relaxed);
                        Wrap.store_f(version.load(),
                            [&]() -> GL::foot { return (float)i; });
                        auto g{ Wrap.guard_critical_section() };
                        Wrap.ref() += GL::foot(1);
                        });
                }
            }
            catch (std::exception& e) {
                std::cout << e.what() << std::endl;
            }
        }


    }

#if 0
    while (false) {
        using namespace GL::literals;
        if (1) {
            Function unix_s = wrap_function({}, [](GL::second x, GL::minute y) -> GL::hour { return x + y; });
            Function unix_s_1Default = wrap_function({ "", { { "x", nullptr }, { "y", any::instance(1_min) } } }, [](GL::second x, GL::minute y) -> GL::hour { return x + y; });
            Function unix_s_2Default = wrap_function({ "", { { "x", any::instance(1_s) }, { "y", any::instance(1_min) } } }, [](GL::second x, GL::minute y) -> GL::hour { return x + y; });

            std::cout << unix_s.do_call<GL::hour>(1_s, 1_min) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(any::instance(1_s), any::instance(1_min)) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(atomic_any::instance(1_s), atomic_any::instance(1_min)) << std::endl;

            std::cout << unix_s.async_call<GL::hour>(1_s, 1_min).get() << std::endl;
            std::cout << unix_s.async_call<GL::hour>(any::instance(1_s), any::instance(1_min)).get() << std::endl;
            std::cout << unix_s.async_call<GL::hour>(atomic_any::instance(1_s), atomic_any::instance(1_min)).get() << std::endl;

            std::cout << GL::prints(GL::string(R"(
Argument Error(s): 
    Correct Inputs:
        Standard:   %f; 
        Any:        %f; 
        Atomic Any: %f; 
    1 Wrong Input:
        Standard:   %f; 
        Any:        %f; 
        Atomic Any: %f;
    2 Wrong Inputs:
        Standard:   %f; 
        Any:        %f; 
        Atomic Any: %f;
    Missing Input (No Default):
        Standard:   %f; 
        Any:        %f; 
        Atomic Any: %f;
    2 Missing Inputs (No Default):
        All:        %f;
    Missing Input (1 Default):
        Standard:   %f; 
        Any:        %f; 
        Atomic Any: %f;
    2 Missing Inputs (1 Default):
        All:        %f;
    Missing Input (2 Default):
        Standard:   %f; 
        Any:        %f; 
        Atomic Any: %f;
    2 Missing Inputs (2 Default):
        All:        %f;
)").remove_leading_and_trailing_whitespace(),
unix_s.argument_error(1_s, 1_min),
unix_s.argument_error(any::instance(1_s), any::instance(1_min)),
unix_s.argument_error(atomic_any::instance(1_s), atomic_any::instance(1_min)),

unix_s.argument_error(1_min, 1_min),
unix_s.argument_error(any::instance(1_min), any::instance(1_min)),
unix_s.argument_error(atomic_any::instance(1_min), atomic_any::instance(1_min)),

unix_s.argument_error(1_min, 1_s),
unix_s.argument_error(any::instance(1_min), any::instance(1_s)),
unix_s.argument_error(atomic_any::instance(1_min), atomic_any::instance(1_s)),

unix_s.argument_error(1_s),
unix_s.argument_error(any::instance(1_s)),
unix_s.argument_error(atomic_any::instance(1_s)),
unix_s.argument_error(),

unix_s_1Default.argument_error(1_s),
unix_s_1Default.argument_error(any::instance(1_s)),
unix_s_1Default.argument_error(atomic_any::instance(1_s)),
unix_s_1Default.argument_error(),

unix_s_2Default.argument_error(1_s),
unix_s_2Default.argument_error(any::instance(1_s)),
unix_s_2Default.argument_error(atomic_any::instance(1_s)),
unix_s_2Default.argument_error()
);
        }
        if (1) {
            Function unix_s = wrap_function({}, [](GL::second x, GL::minute y) -> any { return any::instance<GL::hour>(x + y); });
            std::cout << unix_s.do_call<GL::hour>(1_s, 1_min) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(any::instance(1_s), any::instance(1_min)) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(atomic_any::instance(1_s), atomic_any::instance(1_min)) << std::endl;

            std::cout << unix_s.async_call<GL::hour>(1_s, 1_min).get() << std::endl;
            std::cout << unix_s.async_call<GL::hour>(any::instance(1_s), any::instance(1_min)).get() << std::endl;
            std::cout << unix_s.async_call<GL::hour>(atomic_any::instance(1_s), atomic_any::instance(1_min)).get() << std::endl;
        }
        if (1) {
            Function unix_s = wrap_function({}, [](GL::second x, GL::minute y) -> atomic_any { return atomic_any::instance<GL::hour>(x + y); });
            std::cout << unix_s.do_call<GL::hour>(1_s, 1_min) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(any::instance(1_s), any::instance(1_min)) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(atomic_any::instance(1_s), atomic_any::instance(1_min)) << std::endl;

            std::cout << unix_s.async_call<GL::hour>(1_s, 1_min).get() << std::endl;
            std::cout << unix_s.async_call<GL::hour>(any::instance(1_s), any::instance(1_min)).get() << std::endl;
            std::cout << unix_s.async_call<GL::hour>(atomic_any::instance(1_s), atomic_any::instance(1_min)).get() << std::endl;
        }

        if (1) {
            Function unix_s = wrap_function({}, [](GL::second x, GL::datetime y) -> GL::hour { return x + (GL::minute)y; });
            auto N = GL::datetime::Now();
            std::cout << unix_s.do_call<GL::hour>(0_s, N) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(120_s, N) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(12000_s, N) << std::endl;
            std::cout << unix_s.do_call<GL::hour>(120000000000_s, N) << std::endl;
        }
        if (1) {
            Function unix_s = wrap_function({}, [](GL::datetime y, GL::second x) -> GL::datetime { return y + x; });
            auto N = GL::datetime::Now();
            std::cout << unix_s.do_call<GL::datetime>(N, 0_s) << std::endl;
            std::cout << unix_s.do_call<GL::datetime>(N, 120_s) << std::endl;
            std::cout << unix_s.do_call<GL::datetime>(N, 1_d) << std::endl;
            std::cout << unix_s.do_call<GL::datetime>(N, 12000_s) << std::endl;
            std::cout << unix_s.do_call<GL::datetime>(N, 1200000_s) << std::endl;
            std::cout << unix_s.do_call<GL::datetime>(N, 120000000_s) << std::endl;
        }

        while (true) {
            if (1) {
                Function converter = wrap_converter<GL::foot, GL::value>();
                GL::stopwatch_group timer2("wrap_converter<GL::foot, GL::value>");
                GL::parallel::For(0, 1'000'000, [&](size_t i) {
                    auto timer = timer2.debug_timer();
                    if (converter.do_call<GL::value>(GL::foot(i)) != GL::foot(i)) throw "DID NOT EQUAL";
                    });
            }
            if (1) {
                Function converter = wrap_converter<GL::foot, GL::value>();
                GL::stopwatch_group timer2("wrap_converter<GL::foot, GL::value>");
                GL::parallel::For(0, 1'000'000, [&](size_t i) {
                    auto timer = timer2.debug_timer();
                    if (converter.do_call<::any>(GL::foot(i)).cast<GL::value>() != GL::foot(i)) throw "DID NOT EQUAL";
                    });
            }
            if (1) {
                auto converter = GL::make_converter< GL::foot, GL::value>();
                GL::stopwatch_group timer2("GL::make_converter< GL::foot, GL::value>");
                GL::parallel::For(0, 1'000'000, [&](size_t i) {
                    auto timer = timer2.debug_timer();
                    if (converter->operator()(GL::any::fast_any::instance(GL::foot(i))).cast<GL::value>() != GL::foot(i)) throw "DID NOT EQUAL";
                    });
            }
        }





        if (1) {
            Function converter = wrap_converter<GL::value, GL::foot>();
            GL::stopwatch_group timer2("wrap_converter<GL::value, GL::foot>");
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();
                if (converter.do_call<GL::foot>(GL::value(GL::foot(i))) != GL::foot(i)) throw "DID NOT EQUAL";
                });
        }



        if (1) {
            Function converter = wrap_function({ "int_to_double", { { "from", nullptr } }, "Compiled function to convert between types.", true }, [](int x) -> double { return x; });
            GL::stopwatch_group timer2("int_to_double FAST");
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();
                if (converter.do_call<double>((int)i) != (double)(int)i) throw "DID NOT EQUAL";
                });
        }
        if (1) {
            Function converter = wrap_converter<int, double>();
            GL::stopwatch_group timer2("wrap_converter<int, double>");
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();
                if (converter.do_call<double>((int)i) != (double)(int)i) throw "DID NOT EQUAL";
                });
        }
        if (1) {
            Function converter = wrap_function({ "int_to_double", { { "from", nullptr } }, "Compiled function to convert between types.", false }, [](int const& x) -> double { return x; });
            GL::stopwatch_group timer2("int_to_double SLOW");
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();
                if (converter.do_call<double>((int)i) != (double)(int)i) throw "DID NOT EQUAL";
                });
        }











        std::cout << "Linear:\n";
        if (1) {
            GL::stopwatch_group timer2;
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                any temp;
                switch (i % 3) {
                case 0: temp = any::instance(100); break;
                case 1: temp = any::instance(100.0); break;
                case 2: temp = any::instance(100.0f); break;
                }
                });
        }
        if (1) {
            GL::stopwatch_group timer2;
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                any temp = any::instance(std::string("TEST"));
                temp = any::instance(100);
                temp.cast<int>() += 100;
                if (temp.cast<int>() != 200) throw "SHOULD HAVE MATCHED";
                });
        }
        if (1) {
            GL::stopwatch_group timer2;
            any temp = any::instance(GL::meter(0));
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                temp.cast<GL::meter>() += GL::meter(100);
                });
        }

        std::cout << "Atomic, Linearly:\n";
        if (1) {
            GL::stopwatch_group timer2;
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                atomic_any temp;
                switch (i % 3) {
                case 0: temp = atomic_any::instance(100); break;
                case 1: temp = atomic_any::instance(100.0); break;
                case 2: temp = atomic_any::instance(100.0f); break;
                }
                });
        }
        if (1) {
            GL::stopwatch_group timer2;
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                atomic_any temp = atomic_any::instance(std::string("TEST"));
                temp = atomic_any::instance(100);
                temp.cast<int>() += 100;
                if (temp.cast<int>() != 200) throw "SHOULD HAVE MATCHED";
                });
        }
        if (1) {
            GL::stopwatch_group timer2;
            atomic_any temp = atomic_any::instance(GL::meter(0));
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                temp.cast<GL::meter>() += GL::meter(100);
                });
        }

        std::cout << "Atomic, In Parallel:\n";
        if (1) {
            GL::stopwatch_group timer2;
            atomic_any temp;
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                switch (i % 3) {
                case 0: temp = atomic_any::instance(100); break;
                case 1: temp = atomic_any::instance(100.0); break;
                case 2: temp = atomic_any::instance(100.0f); break;
                }
                });
        }
        if (1) {
            GL::stopwatch_group timer2;
            atomic_any temp = atomic_any::instance(100);
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                switch (i % 3) {
                case 0: temp = temp + GL::type::Const; break;
                case 1: temp = temp + GL::type::Reference; break;
                case 2: temp = temp + GL::type::Temporary; break;
                }
                });
        }
        if (1) {
            GL::stopwatch_group timer2;
            atomic_any temp = atomic_any::instance(GL::meter(0));
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();
                temp.cast<GL::meter>() += GL::meter(100);
                });
        }

        std::cout << "Linear with Atomics:\n";
        if (1) {
            GL::stopwatch_group timer2;
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                atomic_any temp;
                switch (i % 3) {
                case 0: temp = any::instance(100); break;
                case 1: temp = any::instance(100.0); break;
                case 2: temp = any::instance(100.0f); break;
                }
                });
        }
        if (1) {
            GL::stopwatch_group timer2;
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();

                any temp = any::instance(std::string("TEST"));
                temp = any::instance(100);
                temp.cast<int>() += 100;
                if (temp.cast<int>() != 200) throw "SHOULD HAVE MATCHED";
                });
        }
        if (1) {
            GL::stopwatch_group timer2;
            atomic_any temp = any::instance(GL::meter(0));
            GL::parallel::Std_For(0, 1'000'000, [&](size_t i) {
                auto timer = timer2.debug_timer();
                temp.cast<GL::meter>() += GL::meter(100);
                });
        }

        std::cout << "\n";
    }

    while (false) {
        std::cout << "\n";

        //for (int i = 0; i < 100; ++i)
            //std::cout << GL::util::rand_very_fast() << std::endl;

        // GL::parallel::fire_and_forget([]() {
        if (auto timer = GL::stopwatch::debug_timer("GL::task automatic scheduling"); true) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                auto time{ timer2.debug_timer() };

                GL::parallel_generic_array_allocator<32768> alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::task(0, 1'000, [](size_t) {

                    })->then(0, 1'000, [&](size_t i) {
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
                        })->then(0, 1'000'000, [](size_t) {

                            })->then(0, 1'000'000, [&](size_t i) {
                                if (GL::util::rand_very_fast(0, 100) > 50) {
                                    switch (i % 10) {
                                    case 0:
                                        ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                        break;
                                    case 1:
                                        ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                        break;
                                    case 2:
                                        ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                        break;
                                    case 3:
                                        ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(10, 100)));
                                        break;
                                    case 4:
                                        ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(10, 100)));
                                        break;
                                    case 5:
                                        ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(10, 100)));
                                        break;
                                    case 6:
                                        ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                        break;
                                    case 7:
                                        ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                        break;
                                    case 8:
                                        ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                        break;
                                    case 9:
                                        ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                        break;
                                    default:
                                        break;
                                    }
                                }
                                else if (void* p; ptrs.try_pop(p)) {
                                    alloc.free(p);
                                }
                                });
            }
        }
        // });

        if (auto timer = GL::stopwatch::debug_timer("A1. For 1'000"); false) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                GL::parallel_generic_array_allocator alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::For(0, 1'000, [&](size_t const& i) {
                    if (auto t = timer2.debug_timer()) {
#if 0
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
#endif
                    }
                    });
            }
        }
        if (auto timer = GL::stopwatch::debug_timer("A2. Std_For 1'000"); false) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                GL::parallel_generic_array_allocator alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::Std_For(0, 1'000, [&](size_t const& i) noexcept {
                    if (auto t = timer2.debug_timer()) {
#if 0
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
#endif
                    }
                    });
            }
        }
        if (auto timer = GL::stopwatch::debug_timer("B3. For 1'000 (work)"); false) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                GL::parallel_generic_array_allocator alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::For(0, 1'000, [&](size_t const& i) {
                    if (auto t = timer2.debug_timer()) {
#if 1
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
#endif
                    }
                    });
            }
        }
        if (auto timer = GL::stopwatch::debug_timer("B4. Std_For 1'000 (work)"); false) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                GL::parallel_generic_array_allocator alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::Std_For(0, 1'000, [&](size_t const& i) {
                    if (auto t = timer2.debug_timer()) {
#if 1
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
#endif
                    }
                    });
            }
        }
        if (auto timer = GL::stopwatch::debug_timer("C5. For 1'000'000"); false) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                GL::parallel_generic_array_allocator alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::For(0, 1'000'000, [&](size_t const& i) {
                    if (auto t = timer2.debug_timer()) {
#if 0
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<GL::any>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
#endif
                    }
                    });
            }
        }
        if (auto timer = GL::stopwatch::debug_timer("C6. Std_For 1'000'000"); false) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                GL::parallel_generic_array_allocator alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::Std_For(0, 1'000'000, [&](size_t const& i) noexcept {
                    if (auto t = timer2.debug_timer()) {
#if 0
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<GL::any>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
#endif
                    }
                    });
            }
        }
        if (auto timer = GL::stopwatch::debug_timer("D7. For 1'000'000 (work)"); false) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                GL::parallel_generic_array_allocator alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::For(0, 1'000'000, [&](size_t const& i) {
                    if (auto t = timer2.debug_timer()) {
#if 1
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<GL::any>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
#endif
                    }
                    });
            }
        }
        if (auto timer = GL::stopwatch::debug_timer("D8. Std_For 1'000'000 (work)"); false) {
            GL::stopwatch_group timer2;
            for (int loops = 0; loops < 100; ++loops) {
                GL::parallel_generic_array_allocator alloc;
                GL::atomic_queue<void*> ptrs;
                GL::parallel::Std_For(0, 1'000'000, [&](size_t const& i) {
                    if (auto t = timer2.debug_timer()) {
#if 1
                        if (GL::util::rand_very_fast(0, 100) > 50) {
                            switch (i % 10) {
                            case 0:
                                ptrs.push(alloc.alloc<int>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 1:
                                ptrs.push(alloc.alloc<float>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 2:
                                ptrs.push(alloc.alloc<long double>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 3:
                                ptrs.push(alloc.alloc<std::string>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 4:
                                ptrs.push(alloc.alloc<GL::string>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 5:
                                ptrs.push(alloc.alloc<GL::shared_ptr<std::string>>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 6:
                                ptrs.push(alloc.alloc<any>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            case 7:
                                ptrs.push(alloc.alloc<GL::any>(GL::util::rand_very_fast(100, 1'000)));
                                break;
                            case 8:
                                ptrs.push(alloc.alloc<GL::atomic_bag<std::string>>(GL::util::rand_very_fast(10, 100)));
                                break;
                            case 9:
                                ptrs.push(alloc.alloc<GL::meter>(GL::util::rand_very_fast(100, 10'000)));
                                break;
                            default:
                                break;
                            }
                        }
                        else if (void* p; ptrs.try_pop(p)) {
                            alloc.free(p);
                        }
#endif
                    }
                    });
            }
        }

    }

    while (true) {
        while (0) {
            //GL::fast_atomic_general_allocator alloc;            
            //if (auto timer = GL::stopwatch::debug_timer("fast_atomic_general_allocator"); true) {
            //    for (int i = 0; i < 1'000'000; ++i) {
            //        alloc.Free(alloc.Alloc(GL::util::rand_fast(32,256)));
            //    }
            //    std::vector<void*> ps(1'000'000, nullptr);
            //    for (int i = 0; i < 1'000'000; ++i) {
            //        ps[i] = alloc.Alloc(GL::util::rand_fast(32, 256));
            //    }
            //    for (int i = 0; i < 1'000'000; ++i) {
            //        alloc.Free(ps[i]);
            //    }
            //}

            if (auto timer = GL::stopwatch::debug_timer("parallel_array_allocator float"); false) {
                GL::parallel_array_allocator<float>
                    allocator;

                std::vector<float*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = allocator.alloc((int)GL::util::rand_very_fast(1 << 4, 1 << 16));
                        allocator.free(ptr);
                        });
                    GL::parallel::For_Each(ptrs, [&](float*& p) {
                        p = allocator.alloc((int)GL::util::rand_very_fast(1 << 4, 1 << 16));
                        });
                    GL::parallel::For_Each(ptrs, [&](float*& p) {
                        allocator.free(p);
                        });
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_generic_array_allocator float"); false) {
                GL::parallel_generic_array_allocator
                    allocator;

                std::vector<float*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = allocator.alloc<float>((int)GL::util::rand_very_fast(1 << 4, 1 << 16));
                        allocator.free(ptr);
                        });
                    GL::parallel::For_Each(ptrs, [&](float*& p) {
                        p = allocator.alloc<float>((int)GL::util::rand_very_fast(1 << 4, 1 << 16));
                        });
                    //GL::parallel::For_Each(ptrs, [&](float*& p) {
                    //    allocator.free(p);
                    //});
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("new/delete float"); false) {
                std::vector<float*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        int n = GL::util::rand_very_fast(1 << 4, 1 << 16);
                        auto* ptr = new float[n];
                        delete[] ptr;
                        });
                    GL::parallel::For_Each(ptrs, [&](float*& p) {
                        int n = GL::util::rand_very_fast(1 << 4, 1 << 16);
                        p = new float[n];
                        });
                    GL::parallel::For_Each(ptrs, [&](float*& p) {
                        delete[] p;
                        });
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_array_allocator std::string"); true) {
                GL::parallel_array_allocator<std::string>
                    allocator;

                std::vector<std::string*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = allocator.alloc((int)GL::util::rand_very_fast(1 << 4, 1 << 10));
                        allocator.free(ptr);
                        });
                    GL::parallel::For_Each(ptrs, [&](std::string*& p) {
                        p = allocator.alloc((int)GL::util::rand_very_fast(1 << 4, 1 << 10));
                        // *p = "TESTING";
                        });
                    //GL::parallel::For_Each(ptrs, [&](std::string*& p) {
                    //    allocator.free(p);
                    //});
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_generic_array_allocator std::string"); true) {
                GL::parallel_generic_array_allocator
                    allocator;

                std::vector<std::string*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = allocator.alloc<std::string>((int)GL::util::rand_very_fast(1 << 4, 1 << 10));
                        allocator.free(ptr);
                        });
                    GL::parallel::For_Each(ptrs, [&](std::string*& p) {
                        p = allocator.alloc<std::string>((int)GL::util::rand_very_fast(1 << 4, 1 << 10));
                        });
                    //GL::parallel::For_Each(ptrs, [&](std::string*& p) {
                    //    allocator.free(p);
                    //});
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("new/delete std::string"); true) {
                std::vector<std::string*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        int n = GL::util::rand_very_fast(1 << 4, 1 << 10);
                        auto* ptr = new std::string[n];
                        delete[] ptr;
                        });
                    GL::parallel::For_Each(ptrs, [&](std::string*& p) {
                        int n = GL::util::rand_very_fast(1 << 4, 1 << 10);
                        p = new std::string[n];
                        // *p = "TESTING";
                        });
                    GL::parallel::For_Each(ptrs, [&](std::string*& p) {
                        delete[] p;
                        });
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_array_allocator std::string (linear)"); true) {
                GL::parallel_array_allocator<std::string>
                    allocator;

                std::vector<std::string*> ptrs(2'000, nullptr);
                if (1) {
                    for (int i = 0; i < 1'000'000; ++i) {
                        auto* ptr = allocator.alloc((int)GL::util::rand_very_fast(1 << 4, 1 << 10));
                        allocator.free(ptr);
                    };
                    for (std::string*& p : ptrs) {
                        p = allocator.alloc((int)GL::util::rand_very_fast(1 << 4, 1 << 10));
                    };
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_generic_array_allocator std::string (linear)"); true) {
                GL::parallel_generic_array_allocator
                    allocator;

                std::vector<std::string*> ptrs(2'000, nullptr);
                if (1) {
                    for (int i = 0; i < 1000000; ++i) {
                        auto* ptr = allocator.alloc<std::string>((int)GL::util::rand_very_fast(1 << 4, 1 << 10));
                        allocator.free(ptr);
                    };
                    for (std::string*& p : ptrs) {
                        p = allocator.alloc<std::string>((int)GL::util::rand_very_fast(1 << 4, 1 << 10));
                    };
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("new/delete std::string (linear)"); true) {
                std::vector<std::string*> ptrs(2'000, nullptr);
                if (1) {
                    for (int i = 0; i < 1000000; ++i) {
                        int n = GL::util::rand_very_fast(1 << 4, 1 << 10);
                        auto* ptr = new std::string[n];
                        delete[] ptr;
                    };
                    for (std::string*& p : ptrs) {
                        int n = GL::util::rand_very_fast(1 << 4, 1 << 10);
                        p = new std::string[n];
                    };
                    for (std::string*& p : ptrs) {
                        delete[] p;
                    };
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_allocator GL::epoch_map<int, int> singleton (linear)"); true) {
                GL::atomic_parallel_allocator<GL::epoch_map<int, int>>
                    allocator;

                std::vector<GL::epoch_map<int, int>*> ptrs(2'000, nullptr);
                if (1) {
                    for (int i = 0; i < 1000000; ++i) {
                        auto* ptr = allocator.Alloc();
                        allocator.Free(ptr);
                    };
                    for (auto*& p : ptrs) {
                        p = allocator.Alloc();
                    };
                    for (auto*& p : ptrs) {
                        allocator.Free(p);
                    };
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_allocator GL::epoch_map<int, int> singleton"); true) {
                GL::atomic_parallel_allocator<GL::epoch_map<int, int>>
                    allocator;

                std::vector<GL::epoch_map<int, int>*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = allocator.Alloc();
                        allocator.Free(ptr);
                        });
                    GL::parallel::For_Each(ptrs, [&](GL::epoch_map<int, int>*& p) {
                        p = allocator.Alloc();
                        });
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_generic_singleton_array_allocator GL::epoch_map<int, int> singleton (linear)"); true) {
                GL::parallel_generic_singleton_array_allocator
                    allocator;

                std::vector<GL::epoch_map<int, int>*> ptrs(2'000, nullptr);
                if (1) {
                    for (int i = 0; i < 1000000; ++i) {
                        auto* ptr = allocator.alloc<GL::epoch_map<int, int>>();
                        allocator.free(ptr);
                    };
                    for (auto*& p : ptrs) {
                        p = allocator.alloc<GL::epoch_map<int, int>>();
                    };
                    for (auto*& p : ptrs) {
                        allocator.free(p);
                    };
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_generic_singleton_array_allocator GL::epoch_map<int, int> singleton"); true) {
                GL::parallel_generic_singleton_array_allocator
                    allocator;

                std::vector<GL::epoch_map<int, int>*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = allocator.alloc<GL::epoch_map<int, int>>();
                        allocator.free(ptr);
                        });
                    GL::parallel::For_Each(ptrs, [&](GL::epoch_map<int, int>*& p) {
                        p = allocator.alloc<GL::epoch_map<int, int>>();
                        });
                    //GL::parallel::For_Each(ptrs, [&](GL::epoch_map<int, int>*& p) {
                    //    allocator.free(p);
                    //});
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("new/delete GL::epoch_map<int, int> singleton (linear)"); true) {
                std::vector<GL::epoch_map<int, int>*> ptrs(2'000, nullptr);
                if (1) {
                    for (int i = 0; i < 1000000; ++i) {
                        auto* ptr = new GL::epoch_map<int, int>();
                        delete ptr;
                    };
                    for (auto*& p : ptrs) {
                        p = new GL::epoch_map<int, int>();
                    };
                    for (auto*& p : ptrs) {
                        delete p;
                    };
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("new/delete GL::epoch_map<int, int> singleton"); true) {
                std::vector<GL::epoch_map<int, int>*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = new GL::epoch_map<int, int>();
                        delete ptr;
                        });
                    GL::parallel::For_Each(ptrs, [&](GL::epoch_map<int, int>*& p) {
                        p = new GL::epoch_map<int, int>();
                        });
                    GL::parallel::For_Each(ptrs, [&](GL::epoch_map<int, int>*& p) {
                        delete p;
                        });
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("parallel_generic_singleton_array_allocator float singleton"); true) {
                GL::parallel_generic_singleton_array_allocator
                    allocator;

                std::vector<float*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = allocator.alloc<float>();
                        allocator.free(ptr);
                        });
                    GL::parallel::For_Each(ptrs, [&](float*& p) {
                        p = allocator.alloc<float>();
                        });
                    //GL::parallel::For_Each(ptrs, [&](float*& p) {
                    //    allocator.free(p);
                    //});
                }
            }

            if (auto timer = GL::stopwatch::debug_timer("new/delete float singleton"); true) {
                std::vector<float*> ptrs(2'000, nullptr);
                if (1) {
                    GL::parallel::For(0, 1'000'000, [&](int i) {
                        auto* ptr = new float();
                        delete ptr;
                        });
                    GL::parallel::For_Each(ptrs, [&](float*& p) {
                        p = new float();
                        });
                    GL::parallel::For_Each(ptrs, [&](float*& p) {
                        delete p;
                        });
                }
            }

            //if (auto timer = GL::stopwatch::debug_timer("b_tree"); true) {
            //    GL::fast_atomic_allocator<GL::b_tree<float, int, 10>::b_treeNode, 128> allocator;
            //    GL::thread_object_no_default< GL::b_tree<float, int, 10>> trees;
            //    trees._after_construction = [&allocator](GL::b_tree<float, int, 10>& tree) { tree.nodeAllocator = &allocator; };

            //    GL::parallel::For(0, 1'000'000, [&](int i) {
            //        //for (int i = 0; i < 1'000'000; ++i){
            //        trees->Add(nullptr, i);
            //        if (auto* node = trees->NodeFind(i)) {
            //            if (i % 10 == 0) {
            //                trees->Remove(node);
            //            }
            //        }
            //        else {
            //            throw "ERROR";
            //        }
            //        });
            //}
        }



        if (1) {
            GL::epoch_btree_map<int, int>
                tree;
            GL::stopwatch_group grp("epoch_btree_map 1");
            if (true) {
                GL::parallel::For(0, 1'000'000, [&](int i) {
                    auto time = grp.debug_timer();
                    auto g{ tree.guard_critical_section() };
                    tree[i] = i;
                    });
            }
        }
        if (1) {
            GL::epoch_btree_map<GL::value, int>
                tree;
            GL::stopwatch_group grp("epoch_btree_map 2");
            if (true) {
                GL::parallel::For(0, 1'000'000, [&](int i) {
                    auto time = grp.debug_timer();
                    auto g{ tree.guard_critical_section() };
                    tree[i % 10'000] = i;
                    tree.erase(i % 10'000);
                    });
            }
        }
        if (1) {
            GL::epoch_btree_map<GL::value, int>
                tree;
            GL::stopwatch_group grp("epoch_btree_map 3");
            if (true) {
                GL::parallel::For(0, 1'000'000, [&](int i) {
                    auto time = grp.debug_timer();
                    tree.erase(i % 100);
                    tree[i % 100] = i; // protected (temporarily!) by the epoch-based protections.                     
                    });
            }
        }

        if (1) {
            GL::epoch_btree_map<int, int>
                tree;
            GL::stopwatch_group grp("epoch_btree_map 1 linear");
            if (true) {
                for (auto i = 0; i < 1'000'000; ++i) {
                    auto time = grp.debug_timer();
                    auto g{ tree.guard_critical_section() };
                    tree[i] = i;
                };
            }
        }
        if (1) {
            GL::epoch_btree_map<GL::value, int>
                tree;
            GL::stopwatch_group grp("epoch_btree_map 2 linear");
            if (true) {
                for (auto i = 0; i < 1'000'000; ++i) {
                    auto time = grp.debug_timer();
                    auto g{ tree.guard_critical_section() };
                    tree[i % 10'000] = i;
                    tree.erase(i % 10'000);
                };
            }
        }
        if (1) {
            GL::epoch_btree_map<GL::value, int>
                tree;
            GL::stopwatch_group grp("epoch_btree_map 3 linear");
            if (true) {
                for (auto i = 0; i < 1'000'000; ++i) {
                    auto time = grp.debug_timer();
                    tree.erase(i % 100);
                    tree[i % 100] = i; // protected (temporarily!) by the epoch-based protections.                     
                };
            }
        }
    }
#endif

    while (true) {
        GL::epoch_btree<int, int>
            tree;
        //std::vector<typename decltype(tree)::epoch_btreeNode*> arr;
        //arr.resize(1'000'000);

        //for (int i = 0; i < 100; ++i) {
        //    tree.Add((int)i, i);
        //}
        if (auto timer = GL::stopwatch::debug_timer("epoch_btree"); true) {
            GL::parallel::For(0, 10'000'000, [&](int i) {
                auto g{ tree.guard_critical_section() };
                auto node = tree.Add((int)i, i);
                //arr[i] = node;

                if (*node->object() != i) {
                    std::cout << GL::printf("Intended 1: %i, Found 1: %i\n", i, *node->object());
                }

                //node->unlock();
                //if (!tree.root->validate_node_structure(node)) {                                        
                    //node->validate_node_structure(node);
                    //std::cout << GL::printf("Not validated! %i @ %i\n", i, node->key);
                //}

                //auto node = tree.GetNextLeaf(tree.root, false, true);
                //while (node) {
                //    node = tree.GetNextLeaf(node, true, true);
                //}

                ////if ((i % 10'000) == 0) {
                //    auto g = tree.guard_critical_section();
                //    if (auto node2 = tree.NodeFindSmallestLargerEqual(i, tree.root, false, true)) {
                //        if (*node2->object() != i) {
                //            if (node != node2) {
                //                std::cout << GL::printf("Intended 2: %i, Found 2: %i\n", i, *node2->object());
                //                node2 = tree.NodeFindSmallestLargerEqual(i, tree.root, true, true);
                //                if (*node2->object() != i) {
                //                    std::cout << GL::printf("Intended 3: %i, Found 3: %i\n", i, *node2->object());
                //                }
                //            }
                //        }
                //        node2->unlock_shared();
                //        
                //        
                //        //while (node) {
                //        //    std::cout << *node->object() << std::endl;
                //        //    node = tree.GetNextLeaf(node, true, true);
                //        //}
                //    }
                ////}

                });

            GL::parallel::For(0, 10'000'000, [&](int i) {
                auto g{ tree.guard_critical_section() };
                if (auto [node2, locker] = tree.NodeFindSmallestLargerEqual(i, false); node2) {
                    if (*node2->object() != i) {
                        std::cout << GL::printf("Intended 4: %i, Found 4: %i\n", i, *node2->object());
                        //if (node2 = arr[i]) {
                        //    if (*node2->object() != i) {
                        //        std::cout << GL::printf("Intended 4.1: %i, Found 4.1: %i\n", i, *node2->object());
                        //    }
                        //}

                    }
                }
                });
        }



        auto g = tree.guard_critical_section();
        auto [node, locker] = tree.GetRootShared();
        node = tree.GetNextLeaf(node, locker);
        while (node) {
            std::cout << *node->object() << std::endl;
            node = tree.GetNextLeaf(node, locker);
        }
    }




    // object pooling test. 3-4 times faster than normal allocation / deallocation. 
    while (true) {
        if (auto timer = GL::stopwatch().debug_timer("Normal Allocation / Deletion (int)"); false) {
            GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                auto* p = new int();
                delete p;
                });
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                std::array<int*, 36> arrs;
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = new int();
                }
                for (int j = 0; j < 36; ++j) {
                    delete arrs[j];
                }
                });
        }
        if (auto timer = GL::stopwatch().debug_timer("Normal Allocation / Deletion (GL::string)"); false) {
            GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                auto* p = new GL::string();
                delete p;
                });
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                std::array<GL::string*, 36> arrs;
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = new GL::string();
                }
                for (int j = 0; j < 36; ++j) {
                    delete arrs[j];
                }
                });
        }

        if (auto timer = GL::stopwatch().debug_timer("atomic_parallel_allocator<int>"); true) {
            GL::atomic_parallel_allocator<int> pool;
            GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                auto* p = pool.Alloc();
                pool.Free(p);
                });
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                std::array<int*, 36> arrs;
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = pool.Alloc();
                }
                for (int j = 0; j < 36; ++j) {
                    pool.Free(arrs[j]);
                }
                });
        }
        if (auto timer = GL::stopwatch().debug_timer("atomic_parallel_allocator<GL::string>"); true) {
            GL::atomic_parallel_allocator<GL::string> pool;
            GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                auto* p = pool.Alloc();
                pool.Free(p);
                });
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                std::array<GL::string*, 36> arrs;
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = pool.Alloc();
                }
                for (int j = 0; j < 36; ++j) {
                    pool.Free(arrs[j]);
                }
                });
        }

        //if (auto timer = GL::stopwatch().debug_timer("GL::epoch_search_tree<GL::string, long long, 10>"); false) {
        //    GL::epoch_search_tree<GL::value, size_t, 10> tree;
        //    GL::parallel::For(0, 1'000'000, [&](size_t i) {
        //        auto g = tree.ProtectCurrentEpoch();
        //        if (i % 100 == 0) {
        //            auto ptr = tree.get_or_make(i % 100, [&]() -> GL::value { return i; }, nullptr);
        //            tree.Remove(ptr);
        //            ptr->object()->operator=(i);
        //        }
        //        else {
        //            auto ptr = tree.get_or_make(i % 100, [&]() -> GL::value { return i; }, nullptr);
        //            ptr->object()->operator=(i);
        //        }           
        //    });
        //}
        //if (auto timer = GL::stopwatch().debug_timer("GL::epoch_search_tree<GL::string, long long, 10>"); true) {
        //    GL::epoch_search_tree<GL::value, size_t, 10> tree;
        //    GL::parallel::For(0, 1'000'000, [&](size_t i) {
        //        auto g = tree.guard_critical_section();
        //        if (i % 100 == 0) {
        //            auto ptr = tree.get_or_make(i % 100, [&]() -> GL::value { return i; }, nullptr);
        //            tree.Remove(ptr);
        //            ptr->object()->operator=(i);
        //        }
        //        else {
        //            auto ptr = tree.get_or_make(i % 100, [&]() -> GL::value { return i; }, nullptr);                   
        //            ptr->object()->operator=(i);
        //        }
        //    });
        //}



        if (auto timer = GL::stopwatch().debug_timer("fast_atomic_allocator<int> (linear only)"); true) {
            GL::fast_atomic_allocator<int> pool;
            for (long long i = 1'000'000'000ll / (long long)(GL::util::get_hardware_thread_count() * 10); i > 0; --i) {
                auto* p = pool.Alloc();
                pool.Free(p);
            };
            for (long long i = 1'000'000'000ll / (long long)(GL::util::get_hardware_thread_count() * 10); i > 0; --i) {
                std::array<int*, 36> arrs;
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = pool.Alloc();
                }
                for (int j = 0; j < 36; ++j) {
                    pool.Free(arrs[j]);
                }
            };
        }
        if (auto timer = GL::stopwatch().debug_timer("fast_atomic_allocator<int>"); true) {
            GL::fast_atomic_allocator<int> pool;
            GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                auto* p = pool.Alloc();
                pool.Free(p);
                });
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                std::array<int*, 36> arrs;
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = pool.Alloc();
                }
                for (int j = 0; j < 36; ++j) {
                    pool.Free(arrs[j]);
                }
                });
        }
        if (auto timer = GL::stopwatch().debug_timer("fast_atomic_allocator<GL::string>"); true) {
            GL::fast_atomic_allocator<GL::string> pool;
            GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                auto* p = pool.Alloc();
                pool.Free(p);
                });
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                std::array<GL::string*, 36> arrs;
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = pool.Alloc();
                }
                for (int j = 0; j < 36; ++j) {
                    pool.Free(arrs[j]);
                }
                });
        }
        if (false) {
            GL::fast_atomic_allocator<GL::string> pool;
            while (true) {
                if (auto timer = GL::stopwatch().debug_timer("fast_atomic_allocator<GL::string>"); true) {
                    //bool quit = false;
                    //std::thread todo([&]() {
                    //    while (!quit) {
                    //        auto* p = pool.Alloc();
                    //        pool.Free(p);
                    //    }
                    //});
                    GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                        auto* p = pool.Alloc();
                        pool.Free(p);
                        });
                    GL::parallel::For(0, 1'000'000, [&](size_t i) {
                        std::array<GL::string*, 36> arrs;
                        for (int j = 0; j < 36; ++j) {
                            arrs[j] = pool.Alloc();
                        }
                        for (int j = 0; j < 36; ++j) {
                            pool.Free(arrs[j]);
                        }
                        });
                    //quit = true;
                    //todo.join();
                }
                if (auto timer = GL::stopwatch().debug_timer("fast_atomic_allocator<GL::string> consumer-producer system"); true) {
                    concurrency::concurrent_queue< GL::string* > ptrs;
                    GL::parallel::For(0, 10'000'000, [&](size_t i) {
                        if (i % 2 == 0)
                            ptrs.push(pool.Alloc());
                        else {
                            GL::string* p;
                            if (ptrs.try_pop(p)) {
                                pool.Free(p);
                            }
                        }
                        });
                    GL::string* p;
                    while (ptrs.try_pop(p)) {
                        pool.Free(p);
                    }
                }
            }
        }

        if (auto timer = GL::stopwatch().debug_timer("fast_atomic_epoch_allocator<int> (linear only)"); true) {
            GL::fast_atomic_epoch_allocator<int> pool;

            for (long long i = 1'000'000'000ll / (long long)(GL::util::get_hardware_thread_count() * 10); i > 0; --i) {
                auto* p = pool.Alloc();
                auto g = pool.guard_critical_section();
                pool.Free(p);
            };
            for (long long i = 1'000'000'000ll / (long long)(GL::util::get_hardware_thread_count() * 10); i > 0; --i) {
                std::array<int*, 36> arrs;
                auto g = pool.guard_critical_section();
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = pool.Alloc();
                }
                for (int j = 0; j < 36; ++j) {
                    pool.Free(arrs[j]);
                }
            };
        }
        if (auto timer = GL::stopwatch().debug_timer("fast_atomic_epoch_allocator<int>"); true) {
            GL::fast_atomic_epoch_allocator<int> pool;
            GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                auto* p = pool.Alloc();
                auto g = pool.guard_critical_section();
                pool.Free(p);
                });
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                std::array<int*, 36> arrs;
                auto g = pool.guard_critical_section();
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = pool.Alloc();
                }
                for (int j = 0; j < 36; ++j) {
                    pool.Free(arrs[j]);
                }
                });
        }
        if (auto timer = GL::stopwatch().debug_timer("fast_atomic_epoch_allocator<GL::string>"); true) {
            GL::fast_atomic_epoch_allocator<GL::string> pool;
            GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                auto* p = pool.Alloc();
                auto g = pool.guard_critical_section();
                pool.Free(p);
                });
            GL::parallel::For(0, 1'000'000, [&](size_t i) {
                std::array<GL::string*, 36> arrs;
                auto g = pool.guard_critical_section();
                for (int j = 0; j < 36; ++j) {
                    arrs[j] = pool.Alloc();
                }
                for (int j = 0; j < 36; ++j) {
                    pool.Free(arrs[j]);
                }
                });
        }
        if (true) {
            GL::fast_atomic_epoch_allocator<GL::string> pool;
            while (true) {
                if (auto timer = GL::stopwatch().debug_timer("fast_atomic_epoch_allocator<GL::string>"); true) {
                    GL::parallel::For(0, 1'000'000'000, [&](size_t i) {
                        auto* p = pool.Alloc();
                        auto g = pool.guard_critical_section();
                        pool.Free(p);
                        });
                    GL::parallel::For(0, 1'000'000, [&](size_t i) {
                        std::array<GL::string*, 36> arrs;
                        for (int j = 0; j < 36; ++j) {
                            arrs[j] = pool.Alloc();
                        }
                        auto g = pool.guard_critical_section();
                        for (int j = 0; j < 36; ++j) {
                            pool.Free(arrs[j]);
                        }
                        });
                }
                if (auto timer = GL::stopwatch().debug_timer("fast_atomic_epoch_allocator<GL::string> consumer-producer system"); true) {
                    concurrency::concurrent_queue< GL::string* > ptrs;
                    GL::parallel::For(0, 10'000'000, [&](size_t i) {
                        if (i % 2 == 0) {
                            auto g = pool.guard_critical_section();
                            ptrs.push(pool.Alloc());
                        }
                        else {
                            auto g = pool.guard_critical_section();
                            GL::string* p;
                            if (ptrs.try_pop(p)) {
                                pool.Free(p);
                            }
                        }
                        });
                    GL::string* p;
                    auto g = pool.guard_critical_section();
                    while (ptrs.try_pop(p)) {
                        pool.Free(p);
                    }
                }
            }
        }
    }

#if 0
    using namespace GL::literals;
    if (1) {
        Function unix_s = wrap_function({}, [](GL::second x, GL::minute y) -> GL::hour { return x + y; });
        std::cout << unix_s.do_call<GL::hour>(1_s, 1_min) << std::endl;
    }
    if (1) {
        Function unix_s = wrap_function({}, [](GL::second x, GL::datetime y) -> GL::hour { return x + (GL::minute)y; });
        auto N = GL::datetime::Now();
        std::cout << unix_s.do_call<GL::hour>(0_s, N) << std::endl;
        std::cout << unix_s.do_call<GL::hour>(120_s, N) << std::endl;
        std::cout << unix_s.do_call<GL::hour>(12000_s, N) << std::endl;
        std::cout << unix_s.do_call<GL::hour>(120000000000_s, N) << std::endl;
    }
    if (1) {
        Function unix_s = wrap_function({}, [](GL::datetime y, GL::second x) -> GL::datetime { return y + x; });
        auto N = GL::datetime::Now();
        std::cout << unix_s.do_call<GL::datetime>(N, 0_s) << std::endl;
        std::cout << unix_s.do_call<GL::datetime>(N, 120_s) << std::endl;
        std::cout << unix_s.do_call<GL::datetime>(N, 1_d) << std::endl;
        std::cout << unix_s.do_call<GL::datetime>(N, 12000_s) << std::endl;
        std::cout << unix_s.do_call<GL::datetime>(N, 1200000_s) << std::endl;
        std::cout << unix_s.do_call<GL::datetime>(N, 120000000_s) << std::endl;
    }

    while (1) {
        switch ((int)std::floor(GL::util::rand(0, 15.999))) {
        case 0: {
            GL::string ref = "this";
            if (auto timer = GL::stopwatch().debug_timer("direct function call w/o converters (unboxed value)\t")) {
                // for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    (void)ref.begins_with("this");
                    });
            }
        } break;
        case 1: {
            GL::string ref = "this";
            if (auto timer = GL::stopwatch().debug_timer("direct function call w/o converters (unboxed ref)\t")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    GL::string& Ref = ref;
                    (void)Ref.begins_with("this");
                    });
            }
        } break;
        case 2: {
            auto boxed = any::instance(GL::make_shared<GL::string>("this"));
            if (auto timer = GL::stopwatch().debug_timer("direct function call w/o converters (from boxed GL::shared_ptr)\t")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    (void)boxed.cast<GL::string&>().begins_with("this");
                    });
            }
        } break;
        case 3: {
            auto boxed = any::instance(GL::string("this"));
            if (auto timer = GL::stopwatch().debug_timer("direct function call w/o converters (from boxed value)\t")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    (void)boxed.cast<GL::string&>().begins_with("this");
                    });
            }
        } break;
        case 4: if (0) {
            //auto boxed = any::instance(GL::string("this"));
            //if (auto timer = GL::stopwatch().debug_timer("direct function call w/o converters (from boxed cast)\t")) {
            //    for (int i = 0; i < 1'000'000; ++i) {
            //        GL::string& Ref = boxed.cast();
            //        (void)Ref.begins_with("this");
            //    }
            //}
        } break;
        case 5: {
            auto callable = GL::make_callable("begins_with", &GL::string::begins_with);
            std::array<GL::any::fast_any, 2> example{
                GL::any::fast_any::instance(GL::string("this")),
                GL::any::fast_any::instance(GL::string("this"))
            };
            if (auto timer = GL::stopwatch().debug_timer("\"this\".begins_with(\"this\") with callable and w/o converters, no conversion needed, w/o return")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    (void)callable->operator()(&example[0], &example[0] + example.size(), false);
                    });
            }
        } break;
        case 6: {
            auto callable{ Const_Member_Function_Caller(&GL::string::begins_with) };

            std::array<any, 2> example{
                any::instance(GL::string("this")),
                any::instance(GL::string("this"))
            };
            if (auto timer = GL::stopwatch().debug_timer("\"this\".begins_with(\"this\") with templatized callable and w/o converters, no conversion needed, w/ return")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    (void)callable.call(&example[0]);
                    });
            }
        } break;
        case 7: {
            Function callable{ wrap_function({}, &GL::string::begins_with) };
            //std::cout << callable.to_string() << std::endl;
            std::array<any, 2> example{
                any::instance(GL::string("this")),
                any::instance(GL::string("this"))
            };
            if (auto timer = GL::stopwatch().debug_timer("\"this\".begins_with(\"this\") with generalized callable and w/o converters, no conversion needed, w/o return")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    (void)callable.do_call(example[0], example[1]);
                    });
            }
        } break;
        case 9: {
            Function callable{ wrap_function({},[](GL::string const& LHS, GL::string const& RHS) -> auto { return LHS.begins_with(RHS); }) };
            //std::cout << callable.to_string() << std::endl;
            std::array<any, 2> example{
                any::instance(GL::string("this")),
                any::instance(GL::string("this"))
            };
            if (auto timer = GL::stopwatch().debug_timer("GL::string::begins_with() with non-capturing lambda function and w/o converters, no conversion needed, w/o return")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    (void)callable.do_call(example[0], example[1]);
                    });
            }
        } break;
        case 10: {
            Function callable{ wrap_function({}, [](GL::string const& LHS, GL::string const& RHS) -> bool { return LHS.begins_with(RHS); }) };
            //std::cout << callable.to_string() << std::endl;
            std::array<any, 2> example{
                any::instance(GL::string("this")),
                any::instance(GL::string("this"))
            };
            if (auto timer = GL::stopwatch().debug_timer("GL::string::begins_with() with do-call w/ return")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    // callable.do_call<bool>(any(example[0], true), any(example[1], true));
                    callable.do_call<bool>(example[0], example[1]);
                    });

            }
        } break;
        case 11: {
            struct TEST {
                GL::string obj1;
                GL::string obj2;
            };
            std::array<any, 1> example{
                any::instance(TEST{ GL::string("this"), GL::string("that") })
            };
            Function callable{ wrap_function({}, &TEST::obj2) };
            //std::cout << callable.to_string() << std::endl;
            if (auto timer = GL::stopwatch().debug_timer("TEST::obj, w/o return")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    (void)callable.do_call(any(example[0], true));
                    });
            }
        } break;
        case 12: {
            struct TEST {
                GL::string obj1;
                GL::string obj2;
            };
            std::array<any, 1> example{
                any::instance(TEST{ GL::string("this"), GL::string("that") })
            };
            Function callable{ wrap_function({}, &TEST::obj2) };
            //std::cout << callable.to_string() << std::endl;
            if (auto timer = GL::stopwatch().debug_timer("TEST::obj, w/ return")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() { any out;
                (void)callable.do_call<GL::string&>(any(example[0], true));
                // if (callable.do_call<GL::string&>(any(example[0], true)) != GL::string("that")) throw "ERROR";
                    });
            }
        } break;
        case 13: {
            Function callable{ wrap_function({}, [](GL::string const& LHS, GL::string const& RHS) -> bool { return LHS.begins_with(RHS); }) };
            callable.name = "begins_with";
            callable.defaults[1] = any::instance(GL::string("this"));
            // std::cout << callable.to_string() << std::endl;
            std::array<any, 1> example{
                any::instance(GL::string("this"))
            };
            if (auto timer = GL::stopwatch().debug_timer("GL::string::begins_with() with do-call w/o return w/ default value")) {
                // for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    callable.do_call(any(example[0], true));
                    });
            }
        } break;
        case 14: {
            GL::script_type Custom_Type("Custom");
            Function callable{ wrap_function({}, [](any const& LHS, any const& RHS) -> bool {
                return LHS.cast<GL::string const&>().begins_with(RHS.cast<GL::string const&>());
            }) };
            callable.name = "begins_with";
            callable.arguments[0] = Custom_Type.load();
            callable.arguments[1] = Custom_Type.load();
            callable.defaults[1] = any::instance(GL::string("this"));

            // std::cout << callable.to_string() << std::endl;
            std::array<any, 1> example{
                any::instance(GL::string("this"))
            };
            if (auto timer = GL::stopwatch().debug_timer("Custom::begins_with(LHS, RHS) with do-call w/o return w/ default value")) {
                //for (int i = 0; i < 1'000'000; ++i) {
                GL::parallel::For(0, 1'000'000, [&]() {
                    callable.do_call(any(example[0], true));
                    });
            }
        } break;
        case 15: {
            Function callable{ []() {
                Function out { wrap_function({}, [](GL::string const& LHS, GL::string const& RHS) -> bool { return LHS.begins_with(RHS); }) };
                out.name = "begins_with";
                out.defaults[1] = any::instance(GL::string("this"));
                return out;
            }() };
            std::array<any, 1> example{
                any::instance(GL::string("this"))
            };
            if (auto timer = GL::stopwatch().debug_timer("GL::string::begins_with() with async_call w/o return w/ default value")) {
                std::vector<GL::parallel::promise> jobs(1'000'000ull, GL::parallel::promise{});
                GL::parallel::For(0, 1'000'000, [&](size_t i) {
                    jobs[i] = callable.async_call(example[0]);
                    });
            }
        } break;
        }
    }
#endif
    using namespace GL::literals;
    struct F {
        static void ToDo(GL::foot const& i) {
            if (i > 0_ft) throw std::runtime_error("e");
        };
        static GL::meter AsyncTest(GL::meter const& i) {
            return i;
        };
    };

    // in parallel, each thread attempts this parallel-tasking test suite
    GL::parallel::While(
        []() -> bool { return true; },
        []() {
            // casting is automatic for all of these
            //auto task_sequence = GL::parallel::async([]() -> GL::millisecond {
            //    std::cout << "First...\n";
            //    return GL::millisecond(0);
            //}).then([](GL::second t0) -> GL::millisecond {
            //    std::cout << "Second...\n";
            //    return t0;
            //}).then(0, 10'000, [](size_t i, GL::millisecond& t0, GL::parallel::job_base& parent) -> GL::any {
            //    t0 += 1;
            //    return parent.result;
            //}).then([](GL::any const& t0) {
            //    if (t0.cast<GL::millisecond>() != 10'000_ms) throw "SHOULD HAVE MATCHED";
            //    std::cout << "Third and done.\n";
            //});

            GL::value progress = 0;
            //auto task_1 = GL::parallel::async(0, 10'000, [&progress]() {
            //    if ((++progress).mod(1000) == 0) {
            //        std::cout << GL::printf("%i percent\n", (int)(100.0f * ((float)progress / 10'000.0f)));
            //    }
            //    GL::stopwatch sw; sw.reset();
            //    while (sw.check() < 0.001) {}
            //});

            // casting is automatic for this
            GL::parallel::For(0, 1'000'000, [](size_t i) {});
            // no casting required
            GL::parallel::Until(
                []() {},
                []() -> bool { return true; }
            );
            // no casting required
            GL::parallel::While(
                []() -> bool { return false; },
                []() {}
            );
            std::cout << "All jobs submitted.\n";
        }
    );

    return 0;
};

