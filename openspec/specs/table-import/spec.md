# Table import

## Purpose

Maintain the same CSV and TSV import behavior in the Java, C++ and TypeScript editors.

## Requirements

### Requirement: Quoted header delimiter
The importer SHALL respect the first delimiter after a quoted first field, ignoring doubled quotes and separators inside that field.

#### Scenario: CSV with trailing tab padding
- **WHEN** a quoted first column is followed by a comma and the header ends in tab padding
- **THEN** the result has the comma-separated columns and no padding column

#### Scenario: TSV with empty last column
- **WHEN** a quoted first field containing a comma is followed by tabs including a final empty column
- **THEN** the result preserves the comma and the empty column

#### Scenario: Invalid closing quote
- **WHEN** non-whitespace junk follows a closing quote before the delimiter
- **THEN** the importer rejects the record without rewriting the document
