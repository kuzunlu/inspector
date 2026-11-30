#pragma once

#include "Measure.h"

// Saving Measure's results as a report: a folder with report.txt (the numbers), the data as CSV (response.csv,
// levels.csv, curve.csv) and the graphs as PNG pictures.
namespace report
{
// Documents/Inspector reports. Outside any project folder on purpose: a measured model of a paid plugin must never
// end up in a public repo by a careless "git add".
juce::File defaultParent();

// A new folder for these results in defaultParent(): "<plugin> <date> <time>".
juce::File newFolder (const measure::Results& results);

// Writes the report into this folder (made if needed). Returns an error text, or "".
juce::String save (const measure::Results& results, const juce::File& folder);
} // namespace report
