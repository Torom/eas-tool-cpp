#ifndef EAS_REPORT_HPP
#define EAS_REPORT_HPP

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include "eas_analyzer.hpp"

namespace eas {

// Write the formatted EAS V6.0 rating list report (statistics_EAS_ratinglist.txt).
void writeStatisticsReport(const std::string& path,
                           const std::string& input_filename,
                           const EasResults& results);

// Write machine-readable CSV summary to an output stream.
void writeCsvReport(std::ostream& out, const EasResults& results);

// Write categorized, length-sorted interesting wins PGN. Returns number of games written.
int64_t writeInterestingWinsPgn(const std::string& path,
                                const std::vector<GameRecord>& games,
                                const EasResults& results);

// Write non-regular termination (error) won games PGN. Returns number of games written.
int64_t writeErrorGamesPgn(const std::string& path,
                           const std::vector<GameRecord>& games,
                           const EasResults& results);

}  // namespace eas

#endif  // EAS_REPORT_HPP
